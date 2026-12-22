#!/system/bin/sh
# npu-enable.sh: switches the Hexagon NPU (CDSP) on for one game. Run through AYN's PServer (privileged,
# no root) by NeuralScaleNpu.java. Prints one line:
#   NPU ok state=running dev=/dev/fastrpc-cdsp cdsprpcd=running
#   NPU skip reason=<why nothing was loaded>
#   NPU fail ...
# Adapted from gamenative-drm @38a73dc neuralscale/npu/npu-enable.sh (GPL-3.0). Our changes:
#   * loads only on the exact kernel the module was built for (vermagic), not any 6.6.87-*, and only the
#     6.6.87 module (the 5.15 one is not shipped);
#   * our module (sha256 below) puts the devicetree status back when it is unloaded;
#   * the device-node modes and whether cdsprpcd was already running are saved in $STATE before anything
#     is changed, and npu-disable.sh puts them back (upstream left the nodes 0666 until reboot).
#
# The module is needed once per boot, to create the platform device; after that `start` on the remoteproc
# state brings the DSP up without it. Nothing else outlives the script: the staged module copy is deleted
# and panic_on_oops goes back to its old value on every exit path (trap).
set -u

TMP=/data/local/tmp/neuralscale-npu
STATE=/data/local/tmp/neuralscale-npu-state
RPROC_NAME=32300000.remoteproc-cdsp
MODULE=enable_cdsp_kcfi
KERNEL=6.6.87-android15-8-maybe-dirty-4k
SOC=CQ8725S
KO_SHA=fbf98c0c64d6bac817297789f45ad3bb5071b67d5e615207b17e7327b34ed148
NODES="/dev/dma_heap/system /dev/fastrpc-cdsp /dev/adsprpc-smd"
PANIC_FILE="$TMP/panic_old"
HERE=$(dirname "$0")
KO="$HERE/enable_cdsp_6.6.87.ko"

cleanup() {
    if [ -f "$PANIC_FILE" ]; then
        v=$(cat "$PANIC_FILE" 2>/dev/null)
        [ -n "$v" ] && echo "$v" > /proc/sys/kernel/panic_on_oops 2>/dev/null
    fi
    rm -f "$PANIC_FILE" "$TMP/module.ko" 2>/dev/null
    rmdir "$TMP" 2>/dev/null
    return 0
}
trap cleanup EXIT INT TERM HUP

say() { code=$1; shift; echo "NPU $*"; exit "$code"; }

rpdir() {
    for r in /sys/class/remoteproc/remoteproc*; do
        [ -e "$r/name" ] || continue
        [ "$(cat "$r/name" 2>/dev/null)" = "$RPROC_NAME" ] && echo "$r"
    done
}
state() {
    d=$(rpdir)
    [ -n "$d" ] || { echo absent; return; }
    cat "$d/state" 2>/dev/null || echo unknown
}
wait_state() { # <expected> <tenths>
    i=0
    while [ "$i" -lt "$2" ]; do
        [ "$(state)" = "$1" ] && return 0
        sleep 0.1
        i=$((i + 1))
    done
    return 1
}

[ "$(uname -r)" = "$KERNEL" ] || say 0 "skip reason=kernel-$(uname -r)"
[ "$(getprop ro.soc.model)" = "$SOC" ] || say 0 "skip reason=soc-$(getprop ro.soc.model)"

# Save what we change, once, before changing anything: the node modes, and whether the DSP, the module and
# cdsprpcd were off - npu-disable.sh undoes only what this script did, so a DSP another app (our Winlator or
# Eden forks) switched on stays on. A state file left by a session whose disable never ran already holds the
# original values; the nodes may be 0666 by now, so it is not rewritten.
if [ ! -f "$STATE" ]; then
    {
        echo "v2"
        for n in $NODES; do
            [ -e "$n" ] && echo "mode $(stat -c %a "$n" 2>/dev/null) $n"
        done
        [ "$(state)" = running ] || echo "dsp started"
        grep -q "^$MODULE " /proc/modules || echo "module loaded"
        [ "$(getprop init.svc.vendor.cdsprpcd)" = running ] || echo "cdsprpcd started"
    } > "$STATE.new" 2>/dev/null && mv "$STATE.new" "$STATE" || say 1 "fail reason=state-file"
fi

st=$(state)
if [ "$st" != running ]; then
    if [ -z "$(rpdir)" ] && ! grep -q "^$MODULE " /proc/modules; then
        [ -f "$KO" ] || say 1 "fail reason=module-missing"
        sum=$(sha256sum "$KO" 2>/dev/null | cut -d' ' -f1)
        [ "$sum" = "$KO_SHA" ] || say 1 "fail reason=module-changed"
        mkdir -p "$TMP" || say 1 "fail reason=tmp"
        # The loader wants a root-owned copy; the app's files dir is the app's
        cp "$KO" "$TMP/module.ko" && chmod 644 "$TMP/module.ko" || say 1 "fail reason=copy"
        # A fault in module init at the default setting is a reboot. Lower it first and refuse the load if
        # the write did not take; the trap puts the old value back.
        cat /proc/sys/kernel/panic_on_oops > "$PANIC_FILE" 2>/dev/null
        echo 0 > /proc/sys/kernel/panic_on_oops 2>/dev/null
        [ "$(cat /proc/sys/kernel/panic_on_oops 2>/dev/null)" = 0 ] || say 1 "fail reason=panic_on_oops"
        insmod "$TMP/module.ko" 2>/dev/null
        rc=$?
        [ "$rc" -eq 0 ] || say 1 "fail state=$(state) insmod=$rc"
        wait_state running 40
    fi
    st=$(state)
    if [ "$st" = offline ] || [ "$st" = stopped ]; then
        d=$(rpdir)
        [ -n "$d" ] || say 1 "fail reason=no-remoteproc"
        echo start > "$d/state" 2>/dev/null
        wait_state running 40
    fi
    st=$(state)
    [ "$st" = running ] || say 1 "fail state=$st"
fi

# The QNN runtime opens these from the app's user
for n in $NODES; do
    [ -e "$n" ] && chmod 0666 "$n" 2>/dev/null
done
start vendor.cdsprpcd 2>/dev/null
i=0
while [ "$i" -lt 20 ]; do
    [ "$(getprop init.svc.vendor.cdsprpcd)" = running ] && break
    sleep 0.1
    i=$((i + 1))
done

dev=-
[ -e /dev/fastrpc-cdsp ] && dev=/dev/fastrpc-cdsp
say 0 "ok state=$(state) dev=$dev cdsprpcd=$(getprop init.svc.vendor.cdsprpcd)"

#!/system/bin/sh
# npu-disable.sh: switches the Hexagon NPU (CDSP) off after a game. Run through AYN's PServer by
# NeuralScaleNpu.java, at game end and at the next app start if the app died during a game. Prints one line:
#   NPU off state=offline module=unloaded modes=restored
# Adapted from gamenative-drm @38a73dc neuralscale/npu/npu-disable.sh (GPL-3.0). Our changes:
#   * puts back the device-node modes saved by npu-enable.sh (upstream left them 0666 until reboot), and
#     stops cdsprpcd only if npu-enable.sh started it;
#   * lowers panic_on_oops around rmmod too, since our module's exit code runs then.
#
# `stop` releases the DSP (fastrpc removes /dev/fastrpc-cdsp), then the module is unloaded; its exit code
# puts the devicetree status back. The platform device stays registered, owned by the stock remoteproc
# driver, so the next game of this boot only writes `start`. A reboot removes it too.
set -u

RPROC_NAME=32300000.remoteproc-cdsp
MODULE=enable_cdsp_kcfi
TMP=/data/local/tmp/neuralscale-npu
STATE=/data/local/tmp/neuralscale-npu-state
PANIC_FILE="$TMP/panic_old"
RMMOD_PANIC=/data/local/tmp/neuralscale-npu-rmmod-panic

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

restore_panic() {
    for f in "$RMMOD_PANIC" "$PANIC_FILE"; do
        if [ -f "$f" ]; then
            v=$(cat "$f" 2>/dev/null)
            case "$v" in [0-9]) echo "$v" > /proc/sys/kernel/panic_on_oops 2>/dev/null ;; esac
            rm -f "$f" 2>/dev/null
        fi
    done
    return 0
}
trap restore_panic EXIT INT TERM HUP

# What npu-enable.sh changed (its state file). No file: it changed nothing. A file without "v2" is from an
# older enable that didn't record the DSP and the module: both count as ours, as before.
cdsprpcd_ours=0 dsp_ours=0 module_ours=0
if [ -f "$STATE" ]; then
    grep -qx "cdsprpcd started" "$STATE" && cdsprpcd_ours=1
    if grep -qx "v2" "$STATE"; then
        grep -qx "dsp started" "$STATE" && dsp_ours=1
        grep -qx "module loaded" "$STATE" && module_ours=1
    else
        dsp_ours=1 module_ours=1
    fi
fi
# The helper holds the DSP open, so it goes before the stop. Without a state file we never started it.
[ "$cdsprpcd_ours" = 1 ] && stop vendor.cdsprpcd 2>/dev/null

st=$(state)
[ "$dsp_ours" = 1 ] || st=skip  # (on before the game: left on)
case "$st" in
    skip) ;;
    running)
        d=$(rpdir)
        echo stop > "$d/state" 2>/dev/null
        i=0
        while [ "$i" -lt 40 ]; do
            [ "$(state)" = offline ] && break
            sleep 0.1
            i=$((i + 1))
        done
        ;;
    absent|offline|stopped) ;;
    *) say 1 "fail state=$st" ;;
esac

if [ "$module_ours" = 1 ] && grep -q "^$MODULE " /proc/modules; then
    cat /proc/sys/kernel/panic_on_oops > "$RMMOD_PANIC" 2>/dev/null
    echo 0 > /proc/sys/kernel/panic_on_oops 2>/dev/null
    if [ "$(cat /proc/sys/kernel/panic_on_oops 2>/dev/null)" = 0 ]; then
        rmmod "$MODULE" 2>/dev/null
    fi
    # Otherwise the module stays loaded until reboot, which is harmless: it holds no hooks
fi

# Only these exact lines are acted on; the file is root-owned in /data/local/tmp, but check anyway
modes=none
if [ -f "$STATE" ]; then
    modes=restored
    while read -r kind a b; do
        [ "$kind" = mode ] || continue
        case "$a" in [0-7][0-7][0-7]) ;; *) modes=partial; continue ;; esac
        case "$b" in /dev/dma_heap/system|/dev/fastrpc-cdsp|/dev/adsprpc-smd) ;; *) modes=partial; continue ;; esac
        # /dev/fastrpc-cdsp is gone after the stop, which takes its mode with it
        [ -e "$b" ] && { chmod "$a" "$b" 2>/dev/null || modes=partial; }
    done < "$STATE"
    [ "$modes" = restored ] && rm -f "$STATE" 2>/dev/null
fi

restore_panic
rm -f "$TMP/module.ko" 2>/dev/null
rmdir "$TMP" 2>/dev/null

say 0 "off state=$(state) module=$(grep -q "^$MODULE " /proc/modules && echo loaded || echo unloaded) modes=$modes"

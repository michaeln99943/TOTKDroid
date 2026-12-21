# NPU super resolution: third-party notices

`fsr4_qnn.c/.h` and `npu_sr.c/.h` came to TOTKDroid via our Eden and Winlator Odin forks (the Winlator Odin fork's
app/src/main/cpp/fsr4npu/ is where they started).
`fsr4_qnn.c/.h` are adapted from Winlator-NeuralScale (GPL-3.0-or-later) @fbd2a01, Copyright (C) Winlator-NeuralScale
contributors, which adapted BananaNative's SM8850 HTP v81 runtime. No Qualcomm QNN or Hexagon binaries are included.

## QuickSRNet Small 2x (NPU super-resolution weights)

`android/totkrecompandroid/app/src/main/assets/npu_sr/quicksrnet_small_2x.wpack` holds the QuickSRNet Small 2x weights from Qualcomm's
quic/aimet-model-zoo (release `phase_2_january_artifacts`), trained on DIV2K. The weights were converted to
assets/npu_sr/quicksrnet_small_2x.wpack by `tools/quicksrnet-to-wpack.py` (our own code: clipped to the int8
ranges, kept as int8 with one scale per output filter, stored as a QNN graph file). The original checkpoint is not
included. Licensed BSD-3-Clause. The copyright line below is assumed from Qualcomm's usual notice; it was not
checked against the zoo's LICENSE file (not available offline).

```
BSD 3-Clause License

Copyright (c) 2022 Qualcomm Innovation Center, Inc. All rights reserved.

Redistribution and use in source and binary forms, with or without modification, are permitted provided that
the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this list of conditions and the
   following disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the
   following disclaimer in the documentation and/or other materials provided with the distribution.

3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or
   promote products derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED
WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A
PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY
DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR
OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH
DAMAGE.
```

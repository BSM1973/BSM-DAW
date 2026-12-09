# MUSES v0.2.59 physical qualification (pending)

Hosted CI remains a strict headless timing test, not a physical audio-device certification. Do not waive deadline failures or interpret them as measured hardware xruns. Compare the same commit, Release build and dedicated fixture on a native Apple Silicon Mac.

## Local headless comparison

Use a clean checkout of this QA branch on Apple Silicon with Xcode command line tools, CMake and Ninja. From its root:

```sh
cmake -S . -B build-fast -G Ninja -DCMAKE_BUILD_TYPE=Release -DLIBERTY_NATIVE_PREVIEW=ON -DLIBERTY_MUSES_HOSTED_QA=ON -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0
cmake --build build-fast --parallel 2
bash scripts/muses-register-au-fixture.sh "build-fast/MusesHostedFixture_artefacts/Release/AU/Liberty Muses QA.component"
set -o pipefail
LIBERTY_MUSES_QA_RATE=48000 LIBERTY_MUSES_QA_BLOCK=256 LIBERTY_MUSES_QA_SECONDS=3600 LIBERTY_MUSES_QA_PACED=1 ctest --test-dir build-fast --output-on-failure -V --no-tests=error -R '^LibertyMusesHostedAU$' 2>&1 | tee au-physical-host.log
LIBERTY_MUSES_QA_RATE=48000 LIBERTY_MUSES_QA_BLOCK=256 LIBERTY_MUSES_QA_SECONDS=3600 LIBERTY_MUSES_QA_PACED=1 ctest --test-dir build-fast --output-on-failure -V --no-tests=error -R '^LibertyMusesHostedVST3$' 2>&1 | tee vst3-physical-host.log
```

Record exact SHA, macOS version, Mac model, power mode and results. The above exercises the headless callback, not CoreAudio hardware. Zero inner/outer deadline misses, zero host lock misses, correct latency and PRE/POST parity required.

## Separate physical-device test (not executed)

Use the native Liberty application with the PreSonus Studio 1824C selected as input/output. Start at 48 kHz/256; use authorized real plugins, representative sessions, PRE/POST capture on/off, transport, seek, loop, automation and bypass. Extend to 44.1/48/96/192 kHz and 32/64/128/256/512 wherever supported; document unsupported combinations rather than mark them passed. Record device settings, callback metrics, audible interruptions and available device xrun counters. Do not invent xrun metrics. Run 60-minute endurance and retain evidence. Gold Master remains blocked until both qualification classes are satisfied.

# HP barn source handoff, 2026-12-16

This branch is for comparison with the development checkout. The camera tree
outside this subdirectory matches the HP's working snapshot byte for byte.
See [measurements](../../../docs/cs20-elitebook.md). Compare against the
common base with `git diff 55b7a80 HEAD -- drivers/cs20` on this branch.

- Plain recorder changes are in `../build.sh`, `../recorder.cpp` and
  `../preview.hpp`. The usual recorder build requires the separate SDK.
- Live uses the transferred prebuilt executable. See `../tracker/live.cpp`
  for the supplied source and `../run.sh` for the actual launch settings.
  The one-thread limit and native display reside in `live-threads.cpp` and
  `native/native.cpp`. The experimental `native/fast.cpp` is disabled by default.
- To reproduce the adapters for that specific binary and OpenCV 4.6 build,
  run `bash drivers/cs20/elitebook/build-adapters.sh` from the repository root.
  For a new Live build, port the changes directly to source and remove the
  adapter preloads. Preserve the shared replay layout. Do not apply a second
  scaling change on top of the adapters.
- No SDK, generated MATLAB inputs, prebuilt executables or takes are included.
  The operational HP directory remains separate from Git.

# RT Linux evaluation

To prepare a new control platform (EtherCAT master, ROS 2 EtherCAT stack,
CS20 camera), follow [docs/platform-preparation.md](docs/platform-preparation.md).

# Depth recording and tuning workflow
1. In Simulink, run `harness_test.slx` to produce a synthetic depth recording MAT-file.
2. For a real CS20 take, run `bash drivers/cs20/run.sh` from this repository root.
3. In MATLAB, open the test folder `../simulink-robot-models/test/subsystems/test_detection`.
4. Open a chosen MAT-file with `launchDetectionTests('recording.mat')` or `t_DetectionUI('recording.mat')`.
5. For the newest camera take, run `load_latest_vid_to_detectionUI`; it converts and opens it in `t_DetectionUI`.
6. Pause on an edge case in `t_DetectionUI` and press **Save udder image** to store its depth and calibration MAT-file.
7. Launch the second app with `tuner = UdderImageTuning;`.
8. Load multiple saved edge-case MAT-files to compare the selected pipeline stage with final detections side by side.
9. Tune the sliders across cases, then use **Store new defaults** to update detector parameters and history.

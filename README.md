# AquaMapper 3D

A standalone C++17 and FreeGLUT simulation of the [AquaMapper robotic boat](https://github.com/AzizulHakim00/AquaMapping). Pilot a twin-hull boat around a training tank, lower its probe at nine sampling points, and build a water-quality map. The app runs offline with simulated pH, relative turbidity, and temperature. A capture takes 1.4 seconds and requires the boat to stop inside the selected ring.

The scene is built from OpenGL geometry in one `main.cpp`. The wave mesh changes shape and highlights over time. The hull rocks and banks, the propellers spin, and wake lines spread and fade with motion. During capture, the probe descends, ripples spread, a progress bar fills, and the marker pulses when the reading is recorded. The camera eases between the tank overview, boat-follow view, and overhead view.

## Build and run

**Windows with MSYS2 UCRT64.** Run the following in the UCRT64 terminal. The first command installs the compiler and FreeGLUT.

```bash
pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-freeglut
g++ -std=c++17 -O2 main.cpp -o AquaMapper3D.exe -lfreeglut -lopengl32 -lglu32
./AquaMapper3D.exe
```

**Ubuntu or Debian.** Install the dependencies, then build from the repository folder.

```bash
sudo apt install build-essential cmake freeglut3-dev libglu1-mesa-dev
cmake -S . -B build
cmake --build build
./build/aquamapper
```

## Controls

| Key | Action |
| --- | --- |
| W / S or ↑ / ↓ | Move forward or reverse while held |
| A / D or ← / → | Turn left or right while held |
| 1–9 | Select A1–C3 in row order |
| Space | Start sampling inside the selected ring |
| G | Start or pause the guided survey |
| X | Cancel a manual capture or pause the guided survey |
| M | Cycle pH, relative turbidity percentage, and temperature in °C |
| C | Cycle overview, boat-follow, and overhead cameras |
| Tab | Open or close the survey results table |
| E | Export samples to `AquaMapper_samples.csv` |
| H | Toggle the controls overlay |
| Esc | Exit |

### Run the complete demonstration

1. Press **G**. The guided pilot visits every unsampled point, stops, lowers the probe, and collects a reading before moving on.
2. Use **C** during the run to change cameras and **M** to show a different metric. Press **X** or start steering to pause the tour. Press **G** again to resume. Completed points are kept.
3. After the ninth point, the results table opens automatically. It lists the sample count and the three means for each point. Press **E** to export the raw sample log, or **Tab** to return to the tank.

### Pilot manually

**C2** is selected at launch. Hold **W** for about half a second, release it inside the ring, then press **Space**. Use **1–9** to select another point. The ring turns green when the boat is within sampling range. Repeated captures contribute to the point's average. Gray map tiles are unsampled. Cyan through orange shows lower through higher values on a fixed scale for each metric.

Samples live in memory until exit. **E** writes the full current sample log to the working directory and replaces any previous export of the same name. Each row is labeled `SIMULATION`. Turbidity is a relative percentage.

## Verification

```bash
ctest --test-dir build --output-on-failure
./build/aquamapper --smoke-test
./build/aquamapper --demo-test
```

The survey test covers movement limits, proximity and stop requirements, capture timing, cancellation, averaging, CSV output, and a guided run with a pause and resume. The graphical smoke test opens a window, renders 20 frames, and checks for OpenGL errors. The graphical demo test runs an accelerated guided tour, cycles the cameras, and checks that all nine samples and the results screen are reached. Both graphical tests can run under `xvfb-run -a` on Linux.

To run the survey test with only a C++ compiler:

```bash
g++ -std=c++17 -DAQUAMAPPER_HEADLESS main.cpp -o /tmp/aquamapper-test
/tmp/aquamapper-test --self-test
```

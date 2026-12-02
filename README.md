# AquaMapper 3D

A standalone C++17 and FreeGLUT simulation of the [AquaMapper robotic boat](https://github.com/AzizulHakim00/AquaMapping). Drive a twin-hull sampling boat around a training tank, lower its probe at nine sampling points, and build a water-quality map. The project uses standard OpenGL lighting, geometric transforms, an animated water mesh, and two camera views. The main program lives in a single `main.cpp` for a graphics-lab build.

The app runs offline with simulated sensor readings. It uses the same three measurement types and the same 1.4-second sampling interval as AquaMapping's web simulator. In this 3D version, the boat must also stop within the selected marker's ring.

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
| X | Cancel the active capture |
| M | Cycle pH, relative turbidity percentage, and temperature in °C |
| C | Toggle overhead and chase cameras |
| E | Export samples to `AquaMapper_samples.csv` |
| H | Toggle the controls overlay |
| Esc | Exit |

C2 is selected at launch. Hold **W** for about half a second, release it inside the yellow ring, then press **Space**. Wait for the probe to rise and the C2 tile to update. Visit another point and sample it to compare readings. Repeated captures contribute to the point's average. Gray tiles are unsampled. Colored tiles run from cyan (lower) to orange (higher) on a fixed scale for each metric.

Samples live in memory until exit. **E** writes the full current sample log to the working directory and replaces any previous export of the same name. Each row is labeled `SIMULATION`. Turbidity is a relative percentage.

## Verification

```bash
ctest --test-dir build --output-on-failure
./build/aquamapper --smoke-test
```

The survey test covers movement limits, proximity and stop requirements, capture timing, cancellation, averaging, and CSV output. The graphical smoke test opens a window, renders 20 frames, and checks for OpenGL errors. On Linux it can run under `xvfb-run -a` if a display is unavailable.

To run the survey test with only a C++ compiler:

```bash
g++ -std=c++17 -DAQUAMAPPER_HEADLESS main.cpp -o /tmp/aquamapper-test
/tmp/aquamapper-test --self-test
```

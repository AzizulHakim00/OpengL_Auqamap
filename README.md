# AquaMapper 3D

A C++17 and FreeGLUT lab demonstration of the [AquaMapper robotic boat](https://github.com/AzizulHakim00/AquaMapping). The clear-water pond is built as an aquarium with a service dock, a planted bed, glass viewing panels, animated sunlight patterns, and three schools of swimming fish. Use the aquarium camera to see the fish through the front glass.

The enlarged 23.6 m × 23.6 m pond has 16 sampling points from A1 to D4. The redesigned twin-hull boat has two independently animated paddle wheels, motor housings and axles, a servo rudder, a GPS antenna, battery, controller and SD compartments, and a sampling rack. During capture the three probes lower in sequence. A green pulse marks the pH electrode, an amber beam marks the optical turbidity probe, and blue bands move up the temperature probe. These effects illustrate which simulated measurement is active. The phone-shaped monitor shows probe activity, motor commands, rudder angle, local GPS coordinates, the sampling grid, and capture count. In dashboard mode the phone mirrors live data. Use the real website for controls in that mode. It models the survey and actuator behavior in software using simulated measurements.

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

## Play the simulator

Use the tabs above the pond to switch between **Pond**, **Cockpit**, **Map**, **Underwater**, and **Boat**. Every camera follows the same live simulation, so you can switch views without resetting the boat. The cockpit shows active steering and throttle, and you can hold its on-screen direction buttons with the mouse.

For a short manual challenge, select **Mission** and click **Start mission**. Pilot to **D2 → C2 → C3 → B3**, release the controls in each sampling ring, then press **Space** or click **Take sample**. Each saved reading advances the checkpoint. Open **Results** to review the samples.

## Controls

| Key | Action |
| --- | --- |
| P | Open or hide the practice mission panel |
| W / S or ↑ / ↓ | Move forward or reverse while held |
| A / D or ← / → | Turn left or right while held |
| Click a phone tile | Select any of the 16 points locally |
| 1–9 | Quick-select the first nine points in row order |
| Space | Start sampling inside the selected ring |
| G | Start or pause the guided survey |
| F | Start or resume the continuous showcase |
| X | Cancel a manual capture or pause the guided survey |
| M | Cycle pH, relative turbidity percentage, and temperature in °C |
| C | Cycle overview, boat-follow, overhead, aquarium and component cameras |
| V | Jump to the aquarium camera |
| B | Jump to the boat component camera |
| Tab | Open or close the survey results table |
| E | Export samples to `AquaMapper_samples.csv` |
| H | Toggle the controls overlay |
| Esc | Exit |

### Run the continuous showcase

1. Press **F**. After the aquarium intro, the boat pilots through all 16 points and switches cameras as it goes.
2. The results stay on screen for six seconds at the end of each pass. The next pass begins automatically and adds more readings to the same cell averages.
3. Each completed capture is appended to a timestamped `AquaMapper_continuous_*.csv` file in the working folder. **X** pauses the survey, **F** resumes it, and **E** exports the full current log separately.

Press **G** for a single pass over the unsampled points. Use **V** for the aquarium view, **B** for the boat close-up, or **M** to change the phone grid metric.

### Pilot manually

**D2** is selected at launch. Hold **W** for about half a second, release it inside the ring, then press **Space**. Click a tile on the phone to select another point. The ring turns green when the boat is within sampling range. Repeated captures contribute to the point's average. Gray map tiles are unsampled. Cyan through orange shows lower through higher values on a fixed scale for each metric.

Samples live in memory until exit. **E** writes the full current sample log to the working directory and replaces any previous export of the same name. Each row is labeled `SIMULATION`. Turbidity is a relative percentage.

## Pilot from the AquaMapping website

Update both repositories to the 16-point version and run both on one computer. The authenticated AquaMapping website runs the simulator and publishes a small read-only frame to a path on that computer. The desktop app renders that frame. A browser can operate the boat through the existing dashboard login and LAN settings, while the 3D window stays on the host PC.

1. In PowerShell, open the updated [AquaMapping repository](https://github.com/AzizulHakim00/AquaMapping) and start its Spring Boot app with the pond feed enabled.

   ```powershell
   $env:AQUAMAPPER_POND_FRAME = Join-Path $env:TEMP 'aquamapper-pond.frame'
   .\mvnw.cmd spring-boot:run
   ```

2. In a second terminal, start the compiled desktop app using the same path. This example uses PowerShell. Add the UCRT64 toolchain's `bin` folder to PATH if Windows needs to find FreeGLUT's DLL.

   ```powershell
   .\AquaMapper3D.exe --dashboard (Join-Path $env:TEMP 'aquamapper-pond.frame')
   ```

   On Linux, set `AQUAMAPPER_POND_FRAME=/tmp/aquamapper-pond.frame` for Spring Boot, then run `./build/aquamapper --dashboard /tmp/aquamapper-pond.frame`.

3. Sign in as the operator at `http://localhost:8080`. Pick **D2** or another point and click **Pilot to selected point**. You can also hold the website's direction buttons or use the arrow keys on Boat Monitor while signed in as the operator. Release the key to stop. The OpenGL window shows the change in position and heading. Arrival stops the boat automatically.
4. Once the boat arrives, click **Capture sample**. Or click **Start continuous survey** in Boat Monitor to repeat the 16-point route and save each result to the selected session. Watch the probes in the 3D app. Use the web dashboard's **Maps** and **Sample Log** to review or export the same measurements.

The desktop app stops animating actuators if the feed disappears. The web motion lease stops the simulated boat when the operator tab stops renewing it. The pond frame is available only in simulation mode. Its parent directory must exist and be writable by the server.

## Verification

```bash
ctest --test-dir build --output-on-failure
./build/aquamapper --smoke-test
./build/aquamapper --demo-test
```

The survey test covers movement limits, proximity and stop requirements, capture timing, cancellation, averaging, CSV output, and a guided run with a pause and resume. The graphical smoke test opens a window, renders 20 frames, and checks for OpenGL errors. The graphical demo test runs an accelerated guided tour, cycles the cameras, and checks that all 16 samples and the results screen are reached. Both graphical tests can run under `xvfb-run -a` on Linux.

To run the survey test with only a C++ compiler:

```bash
g++ -std=c++17 -DAQUAMAPPER_HEADLESS main.cpp -o /tmp/aquamapper-test
/tmp/aquamapper-test --self-test
```

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <locale>
#include <sstream>
#include <string>
#include <vector>

#ifndef AQUAMAPPER_HEADLESS
#include <GL/freeglut.h>
#endif

namespace {
constexpr float pi = 3.14159265f;
constexpr float spacing = 5.0f;
constexpr int gridSide = 4;
constexpr int cellCount = gridSide * gridSide;
constexpr int launchCell = 13; // D2
constexpr float pondEdge = 11.8f;
constexpr float boatLimit = 10.5f;
constexpr float tourTimeout = 160.0f;
constexpr float captureSeconds = 1.4f;
constexpr float driveSpeed = 3.6f;
constexpr float turnSpeed = 1.75f;
constexpr float captureRadius = 1.45f;
constexpr const char* metrics[] = {"pH", "Relative turbidity (%)", "Temperature (C)"};
constexpr float low[] = {7.20f, 18.0f, 26.80f};
constexpr float high[] = {7.68f, 41.0f, 28.80f};

struct Point { float x, z; };
struct Drive { float throttle = 0, steering = 0; };
struct Sample { int cell; std::array<float, 3> values; };
struct Cell {
    int count = 0;
    std::array<double, 3> total{};
};

Point point(int cell) { return {(cell % gridSide - 1.5f) * spacing, (cell / gridSide - 1.5f) * spacing}; }
std::string label(int cell) {
    return std::string{char('A' + cell / gridSide), char('1' + cell % gridSide)};
}

struct Survey {
    Point boat{-2.5f, 9.3f};
    float heading = 0;
    float remaining = 0;
    int selected = launchCell;
    int metric = 0;
    std::array<Cell, cellCount> map{};
    std::vector<Sample> samples;
    std::string status = "Pilot to D2 to collect your first sample.";

    int coverage() const {
        return static_cast<int>(std::count_if(map.begin(), map.end(),
                                             [](const Cell& cell) { return cell.count > 0; }));
    }

    float distance() const {
        Point target = point(selected);
        return std::hypot(boat.x - target.x, boat.z - target.z);
    }

    void move(float throttle, float steering, float dt) {
        if (remaining > 0) return;
        heading = std::remainder(heading + steering * turnSpeed * dt, 2 * pi);
        boat.x = std::clamp(boat.x + std::sin(heading) * throttle * driveSpeed * dt, -boatLimit, boatLimit);
        boat.z = std::clamp(boat.z - std::cos(heading) * throttle * driveSpeed * dt, -boatLimit, boatLimit);
    }

    void begin(bool driving) {
        if (remaining > 0) return;
        if (driving || distance() > captureRadius) {
            status = "Stop beside " + label(selected) + " to collect a sample.";
            return;
        }
        remaining = captureSeconds;
        status = "Collecting at " + label(selected) + " ...";
    }

    void cancel() {
        if (remaining <= 0) return;
        remaining = 0;
        status = "Capture cancelled.";
    }

    void tick(float dt) {
        if (remaining <= 0) return;
        remaining = std::max(0.0f, remaining - dt);
        if (remaining > 0) return;
        const int jitter = static_cast<int>((samples.size() * 7) % 13) - 6;
        const Sample sample{selected, {
            (730 + selected * 2 + jitter) / 100.0f,
            (190 + selected * 14 + jitter) / 10.0f,
            (2690 + selected * 12 + jitter) / 100.0f
        }};
        samples.push_back(sample);
        Cell& cell = map[selected];
        ++cell.count;
        for (int field = 0; field < 3; ++field) cell.total[field] += sample.values[field];
        status = "Sample saved at " + label(selected) + ".";
    }

    void csv(std::ostream& output, std::size_t first = 0) const {
        output.imbue(std::locale::classic());
        if (first == 0) output << "sample,cell,ph,relative_turbidity_percent,temperature_c,source\n";
        output << std::fixed << std::setprecision(2);
        for (std::size_t i = first; i < samples.size(); ++i) {
            const Sample& item = samples[i];
            output << i + 1 << ',' << label(item.cell);
            for (float value : item.values) output << ',' << value;
            output << ",SIMULATION\n";
        }
    }
};

struct GuidedSurvey {
    // D2 is beside the launch point. The route then sweeps across the tank.
    static constexpr std::array<int, cellCount> route{13, 12, 8, 9, 10, 14, 15, 11, 7, 6, 5, 4, 0, 1, 2, 3};
    bool active = false;
    float hold = 0, review = 0;
    bool continuous = false;
    std::size_t cursor = 0, completedPasses = 0;

    void sampleTaken() {
        if (!active || !continuous) return;
        ++cursor;
        if (cursor == route.size()) {
            cursor = 0;
            ++completedPasses;
            review = 6.0f;
        }
    }

    void stop(Survey& survey) {
        active = false;
        survey.cancel();
        review = 0;
        survey.status = continuous ? "Continuous survey paused. Press F to resume."
                                   : "Guided survey paused. Press G to resume.";
    }

    Drive update(Survey& survey, float dt) {
        if (!active || survey.remaining > 0) return {};
        if (review > 0) {
            review = std::max(0.0f, review - dt);
            survey.status = "Pass " + std::to_string(completedPasses) +
                            " complete. The next pass starts automatically.";
            return {};
        }
        if (hold > 0) {
            hold = std::max(0.0f, hold - dt);
            return {};
        }
        const auto next = continuous ? route.begin() + cursor : std::find_if(route.begin(), route.end(),
            [&](int cell) { return survey.map[cell].count == 0; });
        if (next == route.end()) {
            active = false;
            survey.status = "Survey complete. Press Tab for results or E to export.";
            return {};
        }
        survey.selected = *next;
        const float distance = survey.distance();
        if (distance <= 0.35f) {
            survey.begin(false);
            hold = 0.55f; // Let the probe retract before leaving the marker.
            return {};
        }

        survey.status = continuous ? "Pass " + std::to_string(completedPasses + 1) + ": heading to " + label(*next) + "."
                                   : "Guided survey: heading to " + label(*next) + ".";
        const Point target = point(*next);
        const float heading = std::atan2(target.x - survey.boat.x, survey.boat.z - target.z);
        const float angle = std::remainder(heading - survey.heading, 2 * pi);
        const float steer = std::clamp(angle / (turnSpeed * dt), -1.0f, 1.0f);
        const float power = std::abs(angle) < 0.22f
            ? std::clamp(distance * 0.62f, 0.30f, 0.83f) : 0.0f;
        return {power, steer};
    }
};

bool guidedTest() {
    Survey test;
    GuidedSurvey pilot;
    pilot.active = true;
    constexpr float dt = 1.0f / 60.0f;
    for (int frame = 0; frame < 60 * tourTimeout && pilot.active; ++frame) {
        const Drive drive = pilot.update(test, dt);
        if (test.remaining > 0 && test.samples.empty()) break;
        test.move(drive.throttle, drive.steering, dt);
        test.tick(dt);
    }
    if (test.remaining <= 0) return false;
    pilot.stop(test);
    test.tick(2.0f);
    if (pilot.active || !test.samples.empty()) return false;

    pilot.active = true;
    for (int frame = 0; frame < 60 * tourTimeout && pilot.active; ++frame) {
        const Drive drive = pilot.update(test, dt);
        test.move(drive.throttle, drive.steering, dt);
        test.tick(dt);
    }
    if (pilot.active || test.coverage() != cellCount || test.samples.size() != cellCount) return false;
    for (std::size_t i = 0; i < pilot.route.size(); ++i) {
        if (test.samples[i].cell != pilot.route[i]) return false;
    }
    return true;
}

bool continuousTest() {
    Survey test;
    GuidedSurvey pilot;
    pilot.active = pilot.continuous = true;
    constexpr float dt = 0.025f;
    for (int frame = 0; frame < 16000 && test.samples.size() < 2 * cellCount; ++frame) {
        const auto before = test.samples.size();
        const Drive drive = pilot.update(test, dt);
        test.move(drive.throttle, drive.steering, dt);
        test.tick(dt);
        if (test.samples.size() != before) pilot.sampleTaken();
    }
    if (pilot.completedPasses != 2 || !pilot.active || test.samples.size() != 2 * cellCount || pilot.review <= 0)
        return false;
    for (int i = 0; i < 2 * cellCount; ++i) {
        if (test.samples[i].cell != pilot.route[i % cellCount]) return false;
    }
    return std::all_of(test.map.begin(), test.map.end(), [](const Cell& cell) { return cell.count == 2; });
}

struct PondFrame {
    long long timestamp = 0, samples = 0;
    std::string instance, captureId, captureStatus;
    int connected = 0, target = 7;
    Point position{};
    float heading = 0, remaining = 0;
    Drive drive;
    std::array<float, 3> readings{};

    bool read(std::istream& stream) {
        std::string protocol;
        stream.imbue(std::locale::classic());
        if (!(stream >> protocol >> timestamp >> instance >> connected
                     >> position.x >> position.z >> heading >> drive.throttle >> drive.steering
                     >> target >> remaining >> captureId >> captureStatus
                     >> readings[0] >> readings[1] >> readings[2] >> samples)) return false;
        return protocol == "AQUAMAPPER_POND_2" && (connected == 0 || connected == 1)
            && samples >= 0 && target >= 0 && target < cellCount && remaining >= 0 && remaining <= captureSeconds + 0.01f
            && std::abs(position.x) <= boatLimit + 0.01f && std::abs(position.z) <= boatLimit + 0.01f
            && std::abs(heading) <= pi + 0.01f && std::abs(drive.throttle) <= 1
            && std::abs(drive.steering) <= 1;
    }
};

bool pondFrameTest() {
    PondFrame frame;
    std::istringstream good("AQUAMAPPER_POND_2 1712345678901 test 1 -2.5 7.5 0 0 0 13 0.5 id PENDING 7.34 -999 27.4 2");
    std::istringstream bad("AQUAMAPPER_POND_2 1712345678901 test 1 0 5 0 0 0 16 0.5 id PENDING 7.34 -999 27.4 2");
    return frame.read(good) && frame.target == launchCell && frame.readings[1] == -999 && frame.samples == 2 && !frame.read(bad);
}

struct PracticeMission {
    static constexpr std::array<int, 4> route{13, 9, 10, 6}; // D2, C2, C3, B3
    std::size_t completed = 0;
    bool active = false;

    void start(Survey& survey) {
        completed = 0;
        active = true;
        survey.selected = route.front();
        survey.status = "Practice mission: drive to D2 and collect a sample.";
    }

    void captureSaved(Survey& survey) {
        if (!active || survey.samples.back().cell != route[completed]) return;
        ++completed;
        if (completed == route.size()) {
            active = false;
            survey.status = "Mission complete. Four stations sampled.";
        } else {
            survey.selected = route[completed];
            survey.status = "Checkpoint saved. Pilot to " + label(survey.selected) + ".";
        }
    }
};

bool missionTest() {
    Survey test;
    PracticeMission mission;
    mission.start(test);
    for (int cell : mission.route) {
        if (!mission.active || test.selected != cell) return false;
        test.boat = point(cell);
        test.begin(false);
        test.tick(2);
        mission.captureSaved(test);
    }
    return !mission.active && mission.completed == 4 && test.coverage() == 4;
}

bool selfTest() {
    Survey test;
    test.selected = 0;
    test.begin(false);
    if (test.remaining > 0) return false;
    test.selected = launchCell;
    test.move(1, 0, 0.35f);
    test.begin(true);
    if (test.remaining > 0) return false;
    test.begin(false);
    if (test.remaining <= 0) return false;
    const Point stopped = test.boat;
    test.move(1, 1, 1);
    if (test.boat.x != stopped.x || test.boat.z != stopped.z) return false;
    test.cancel();
    test.tick(2);
    if (!test.samples.empty()) return false;
    test.begin(false);
    test.tick(0.5f);
    if (!test.samples.empty()) return false;
    test.tick(1);
    test.begin(false);
    test.tick(2);
    if (test.samples.size() != 2 || test.map[launchCell].count != 2) return false;
    const double expected = (test.samples[0].values[0] + test.samples[1].values[0]) / 2.0;
    if (std::abs(test.map[launchCell].total[0] / 2 - expected) > 0.00001) return false;
    std::ostringstream csv;
    test.csv(csv);
    if (csv.str().find("1,D2,7.50,36.60,28.40,SIMULATION") == std::string::npos) return false;
    test.move(1, 0, 100);
    return test.boat.z == -boatLimit && guidedTest() && pondFrameTest() && continuousTest() && missionTest();
}

#ifndef AQUAMAPPER_HEADLESS
Survey survey;
GuidedSurvey pilot;
PracticeMission practice;
bool missionOpen = false;
int heldPad = -1;
enum class View { Overview, Chase, Map, Aquarium, Components, Count };
View view = View::Overview;
struct Camera { float x, y, z, targetX, targetY, targetZ; };
Camera camera{16, 22, 25, 0, -1.0f, 0};
struct Wake { Point center; float angle, age, strength; };
std::array<Wake, 64> wake{};
std::size_t nextWake = 0;
float wakeClock = 0, roll = 0, pitch = 0, rudder = 0;
std::array<float, 3> probes{};
constexpr float sensorColors[3][3] = {{0.28f, 0.93f, 0.72f}, {1, 0.67f, 0.29f}, {0.50f, 0.74f, 1}};
std::array<bool, cellCount> remoteVisited{};
bool showcase = false;
float showcaseIntro = 0;
std::string continuousPath;
std::size_t loggedSamples = 0;
bool logFailed = false;
std::array<float, 2> wheelAngle{};
std::string pondPath;
PondFrame remote;
bool remoteAlive = false;
float nextFrameRead = 0;
float savedPulse = 0;
Drive motorInput;
int savedCell = -1;
int width = 1200, height = 760;
bool keys[256]{};
bool controls = true, showingResults = false;
std::string exportStatus;
bool left = false, right = false, up = false, down = false;
float phase = 0;
std::chrono::steady_clock::time_point lastFrame;
int smokeFrames = 0;
bool smoke = false, demoTest = false;

float blend(float current, float goal, float rate, float dt) {
    return current + (goal - current) * (1 - std::exp(-rate * dt));
}

Drive followDashboard(float dt) {
    if (phase >= nextFrameRead) {
        nextFrameRead = phase + 0.065f;
        std::ifstream input(pondPath);
        PondFrame next;
        using namespace std::chrono;
        const auto now = duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
        remoteAlive = next.read(input) && next.timestamp >= now - 1500 && next.timestamp <= now + 1500;
        if (remoteAlive) {
            const bool restart = remote.instance != next.instance;
            if (restart) {
                remoteVisited.fill(false);
                survey.boat = next.position;
                survey.heading = next.heading;
            }
            if (!restart && next.captureStatus == "SAVED" &&
                (remote.captureId != next.captureId || remote.captureStatus != next.captureStatus)) {
                savedCell = next.target;
                remoteVisited[next.target] = true;
                savedPulse = 1.2f;
            }
            remote = next;
        }
    }
    if (!remoteAlive || !remote.connected) {
        survey.remaining = 0;
        survey.status = remoteAlive ? "Simulator disconnected from the web dashboard."
                                    : "Waiting for the AquaMapping pond feed.";
        return {};
    }
    survey.boat.x = blend(survey.boat.x, remote.position.x, 17, dt);
    survey.boat.z = blend(survey.boat.z, remote.position.z, 17, dt);
    float headingError = std::remainder(remote.heading - survey.heading, 2 * pi);
    survey.heading = std::remainder(survey.heading + blend(0, headingError, 17, dt), 2 * pi);
    survey.selected = remote.target;
    survey.remaining = std::max(0.0f, remote.remaining);
    if (survey.remaining > 0) survey.status = "Probes collecting at " + label(survey.selected) + ".";
    else if (savedPulse > 0) survey.status = "Sample saved to the dashboard.";
    else if (std::abs(remote.drive.throttle) + std::abs(remote.drive.steering) > 0) {
        survey.status = "Receiving drive commands from AquaMapping.";
    } else {
        survey.status = "Boat stopped. Select a point on the web dashboard.";
    }
    return remote.drive;
}

void updateCamera(float dt) {
    Camera target{16, 22, 25, 0, -1.0f, 0};
    const Point p = survey.boat;
    if (view == View::Chase) {
        const float x = std::sin(survey.heading), z = -std::cos(survey.heading);
        target = {p.x - 4.8f * x, 3.2f, p.z - 4.8f * z, p.x + x, 0.1f, p.z + z};
    } else if (view == View::Map) {
        target = {0, 34, 0.4f, 0, 0, 0};
    } else if (view == View::Aquarium) {
        target = {4.5f, -0.7f, 17.8f, 0.5f, -1.55f, 0};
    } else if (view == View::Components) {
        const float forwardX = std::sin(survey.heading), forwardZ = -std::cos(survey.heading);
        target = {p.x + 2.8f * forwardX - 2.7f * forwardZ, 1.95f,
                  p.z + 2.8f * forwardZ + 2.7f * forwardX, p.x, 0.12f, p.z};
    }
    camera.x = blend(camera.x, target.x, 4, dt);
    camera.y = blend(camera.y, target.y, 4, dt);
    camera.z = blend(camera.z, target.z, 4, dt);
    camera.targetX = blend(camera.targetX, target.targetX, 4, dt);
    camera.targetY = blend(camera.targetY, target.targetY, 4, dt);
    camera.targetZ = blend(camera.targetZ, target.targetZ, 4, dt);
}

void updateEffects(Drive drive, Point before, float dt) {
    motorInput = drive;
    const float speed = std::hypot(survey.boat.x - before.x, survey.boat.z - before.z);
    roll = blend(roll, -drive.steering * 8.0f, 6, dt);
    pitch = blend(pitch, drive.throttle * 4.0f, 6, dt);
    for (int sensor = 0; sensor < 3; ++sensor) {
        const bool lowering = survey.remaining > 0 && captureSeconds - survey.remaining > sensor * 0.12f;
        probes[sensor] = blend(probes[sensor], lowering ? 1.0f : 0.0f, 12, dt);
    }
    rudder = blend(rudder, -drive.steering * 34, 9, dt);
    for (std::size_t i = 0; i < wheelAngle.size(); ++i) {
        const float input = std::clamp(drive.throttle + (i == 0 ? 1 : -1) * drive.steering * 0.55f, -1.0f, 1.0f);
        wheelAngle[i] = std::remainder(wheelAngle[i] - input * 650 * dt, 360.0f);
    }
    savedPulse = std::max(0.0f, savedPulse - dt);
    for (Wake& streak : wake) streak.age += dt;
    wakeClock -= dt;
    if (std::abs(drive.throttle) > 0.05f && speed > 0.002f && wakeClock <= 0) {
        float angle = survey.heading + (drive.throttle < 0 ? pi : 0);
        Point stern{survey.boat.x - std::sin(angle) * 0.9f,
                    survey.boat.z + std::cos(angle) * 0.9f};
        wake[nextWake] = {stern, angle, 0, std::abs(drive.throttle)};
        nextWake = (nextWake + 1) % wake.size();
        wakeClock = 0.07f;
    }
}

void color(float r, float g, float b) { glColor3f(r, g, b); }

void box(float x, float y, float z, float sx, float sy, float sz,
         float r, float g, float b) {
    color(r, g, b);
    glPushMatrix();
    glTranslatef(x, y, z);
    glScalef(sx, sy, sz);
    glutSolidCube(1);
    glPopMatrix();
}

void drawText(float x, float y, const std::string& message, void* font = GLUT_BITMAP_9_BY_15) {
    glRasterPos2f(x, y);
    for (unsigned char ch : message) glutBitmapCharacter(font, ch);
}

float wave(float x, float z) {
    return 0.032f * std::sin(x * 1.6f + z * 0.9f - phase * 2.2f)
         + 0.016f * std::cos(z * 2.2f + phase * 2.9f);
}

void water() {
    glDisable(GL_LIGHTING);
    glEnable(GL_BLEND);
    glDepthMask(GL_FALSE);
    constexpr int steps = 56;
    float step = (2 * pondEdge) / steps;
    for (int row = 0; row < steps; ++row) {
        float z = -pondEdge + row * step;
        glBegin(GL_QUAD_STRIP);
        for (int col = 0; col <= steps; ++col) {
            float x = -pondEdge + col * step;
            for (float edge : {z, z + step}) {
                float shimmer = wave(x, edge);
                const float glint = std::pow(std::max(0.0f,
                    std::sin(x * 2.0f + edge * 1.7f - phase * 3)), 18);
                glColor4f(0.105f + glint * 0.35f, 0.53f + glint * 0.22f,
                          0.68f + glint * 0.24f, 0.22f + glint * 0.16f);
                glVertex3f(x, shimmer, edge);
            }
        }
        glEnd();
    }
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glEnable(GL_LIGHTING);
}

void ring(Point p, float radius, float y, GLenum primitive = GL_LINE_LOOP) {
    glBegin(primitive);
    if (primitive == GL_TRIANGLE_FAN) glVertex3f(p.x, y, p.z);
    constexpr int segments = 48;
    for (int i = 0; i < segments + (primitive == GL_TRIANGLE_FAN); ++i) {
        float angle = i * 2 * pi / segments;
        glVertex3f(p.x + std::cos(angle) * radius, y, p.z + std::sin(angle) * radius);
    }
    glEnd();
}

void drawWake() {
    glDisable(GL_LIGHTING);
    glEnable(GL_BLEND);
    glDepthMask(GL_FALSE);
    glBegin(GL_LINES);
    for (const Wake& streak : wake) {
        if (streak.strength == 0 || streak.age >= 2.0f) continue;
        const float fade = 1 - streak.age / 2.0f;
        for (float side : {-1.0f, 1.0f}) {
            for (int end = 0; end < 2; ++end) {
                const float across = side * (0.34f + streak.age * 0.44f + end * 0.22f);
                const float behind = 0.16f + streak.age * 0.48f + end * 0.21f;
                const float x = streak.center.x + std::cos(streak.angle) * across
                              - std::sin(streak.angle) * behind;
                const float z = streak.center.z + std::sin(streak.angle) * across
                              + std::cos(streak.angle) * behind;
                const bool onWater = std::max(std::abs(x), std::abs(z)) < pondEdge - 0.05f;
                glColor4f(0.53f, 0.89f, 0.94f, onWater ? fade * streak.strength * 0.72f : 0);
                glVertex3f(x, wave(x, z) + 0.019f, z);
            }
        }
    }
    glEnd();
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glEnable(GL_LIGHTING);
}

void tank() {
    box(0, -3.65f, 0, 50, 0.3f, 50, 0.13f, 0.19f, 0.22f);
    constexpr float rim = pondEdge + 0.15f;
    // Short service dock, with railings and a station console.
    box(-13.75f, 0.15f, 4.0f, 3.25f, 0.44f, 5.2f, 0.25f, 0.33f, 0.35f);
    for (int i = 0; i < 13; ++i) {
        box(-13.75f, 0.39f, 1.6f + i * 0.40f, 3.17f, 0.07f, 0.35f,
            0.43f, 0.45f, 0.42f);
    }
    for (float z : {1.5f, 3.9f, 6.5f}) {
        box(-15.21f, 0.82f, z, 0.095f, 0.91f, 0.095f, 0.53f, 0.62f, 0.65f);
    }
    box(-15.21f, 1.23f, 4, 0.09f, 0.09f, 5.1f, 0.53f, 0.62f, 0.65f);
    box(-14.1f, 0.95f, 6.05f, 0.51f, 1.1f, 0.58f, 0.20f, 0.26f, 0.28f);
    box(-14.1f, 1.47f, 6.38f, 0.41f, 0.29f, 0.09f, 0.10f, 0.72f, 0.66f);
    for (float x : {-rim, rim}) {
        for (float z : {-rim, rim}) {
            box(x, 0.56f, z, 0.44f, 0.63f, 0.44f, 0.34f, 0.42f, 0.43f);
            box(x, 0.88f, z, 0.26f, 0.14f, 0.26f, 0.99f, 0.65f, 0.22f);
        }
    }
    // Sight lines through the glass panels stay open below the retaining rim.
    for (float x : {-rim, rim}) {
        for (float z : {-rim, rim}) {
            box(x, -1.71f, z, 0.18f, 3.1f, 0.18f, 0.34f, 0.48f, 0.46f);
        }
    }
    for (float edge : {-rim, rim}) {
        box(edge, 0.06f, 0, 0.35f, 0.5f, 2 * rim + 0.3f, 0.46f, 0.55f, 0.54f);
        box(0, 0.06f, edge, 2 * rim + 0.3f, 0.5f, 0.35f, 0.46f, 0.55f, 0.54f);
        for (float offset : {-10.0f, -6.5f, -3.25f, 0.0f, 3.25f, 6.5f, 10.0f}) {
            box(edge, 0.326f, offset, 0.32f, 0.035f, 0.48f, 0.88f, 0.61f, 0.17f);
            box(offset, 0.326f, edge, 0.48f, 0.035f, 0.32f, 0.88f, 0.61f, 0.17f);
        }
    }
}

float pondBed(float x, float z) {
    return -3.12f + 0.14f * std::cos(x * 0.68f) * std::sin(z * 0.49f)
         + 0.34f * std::pow(std::max(std::abs(x), std::abs(z)) / pondEdge, 4);
}

void ellipsoid(float x, float y, float z, float sx, float sy, float sz, int detail = 10) {
    glPushMatrix();
    glTranslatef(x, y, z);
    glScalef(sx, sy, sz);
    glutSolidSphere(1, detail, detail / 2);
    glPopMatrix();
}

void plants(float x, float z, int patch) {
    const float base = pondBed(x, z);
    for (int stem = 0; stem < 5; ++stem) {
        const float offset = stem * 1.258f + patch;
        const float h = 0.54f + 0.14f * stem;
        const float sway = std::sin(phase * 1.5f + offset) * 0.20f;
        color(0.15f + 0.02f * stem, 0.43f + stem * 0.039f, 0.24f);
        glNormal3f(0, 1, 0.35f);
        glBegin(GL_TRIANGLE_STRIP);
        for (int section = 0; section <= 6; ++section) {
            const float t = section / 6.0f;
            const float px = x + (std::cos(offset) * 0.32f + sway) * t * t;
            const float pz = z + std::sin(offset) * 0.47f * t;
            const float width = 0.085f * (1 - t);
            glVertex3f(px - width, base + h * t, pz);
            glVertex3f(px + width, base + h * t, pz);
        }
        glEnd();
    }
}

void lakebed() {
    glDisable(GL_LIGHTING);
    const int steps = 56;
    for (int row = 0; row < steps; ++row) {
        glBegin(GL_QUAD_STRIP);
        for (int column = 0; column <= steps; ++column) {
            for (int side = 0; side < 2; ++side) {
                const float x = -pondEdge + (2 * pondEdge) * column / steps;
                const float z = -pondEdge + (2 * pondEdge) * (row + side) / steps;
                const float waveA = std::sin(x * 2.7f + z * 2.2f + std::sin(z + phase));
                const float waveB = std::sin(x * 2.1f - z * 3.1f + std::cos(x - phase * 0.8f));
                const float light = std::pow(std::max(0.0f, waveA * waveB), 8);
                const float gravel = std::sin(x * 18 + z * 12) * 0.024f;
                color(0.25f + gravel + light * 0.30f, 0.47f + gravel + light * 0.27f,
                      0.39f + gravel + light * 0.23f);
                glVertex3f(x, pondBed(x, z), z);
            }
        }
        glEnd();
    }
    glEnable(GL_LIGHTING);
    for (int i = 0; i < 110; ++i) {
        const float x = ((i * 91 + 17) % 149) * 0.152f - 11.2f;
        const float z = ((i * 71 + 24) % 137) * 0.164f - 11.2f;
        const float radius = 0.12f + (i % 7) * 0.055f;
        color(0.30f + (i % 5) * 0.055f, 0.43f, 0.38f);
        ellipsoid(x, pondBed(x, z) + 0.035f, z, radius * 1.25f, 0.09f + radius * 0.49f, radius);
    }
    for (int i = 0; i < 30; ++i) {
        const float x = ((i * 37 + 17) % 137) * 0.162f - 11.1f;
        const float z = ((i * 53 + 24) % 149) * 0.151f - 11.1f;
        plants(x, z, i);
    }
}

void fish(float x, float y, float z, float heading, float size, float time, bool gold) {
    glPushMatrix();
    glTranslatef(x, y, z);
    glRotatef(heading * 180 / pi, 0, 1, 0);
    glScalef(size, size, size);
    color(gold ? 0.97f : 0.44f, gold ? 0.56f : 0.78f, gold ? 0.19f : 0.83f);
    ellipsoid(0, 0, 0, 0.155f, 0.22f, 0.54f, 14);
    color(gold ? 0.98f : 0.70f, gold ? 0.78f : 0.89f, gold ? 0.42f : 0.91f);
    ellipsoid(0, -0.08f, -0.04f, 0.143f, 0.13f, 0.44f);
    color(0.05f, 0.13f, 0.15f);
    for (float side : {-1.0f, 1.0f}) {
        ellipsoid(side * 0.116f, 0.065f, -0.355f, 0.042f, 0.041f, 0.041f);
    }
    color(gold ? 0.92f : 0.29f, gold ? 0.39f : 0.64f, gold ? 0.16f : 0.73f);
    glNormal3f(1, 0, 0);
    glBegin(GL_TRIANGLES);
    glVertex3f(0, 0.15f, -0.18f); glVertex3f(0, 0.36f, 0.08f); glVertex3f(0, 0.14f, 0.34f);
    for (float side : {-1.0f, 1.0f}) {
        glVertex3f(side * 0.11f, -0.045f, -0.19f);
        glVertex3f(side * (0.31f + 0.04f * std::sin(time)), -0.12f, 0.15f);
        glVertex3f(side * 0.11f, -0.12f, 0.11f);
    }
    glEnd();
    glTranslatef(0, 0, 0.40f);
    glRotatef(25 * std::sin(time), 0, 1, 0);
    glBegin(GL_TRIANGLE_FAN);
    glVertex3f(0, 0, 0);
    glVertex3f(0, 0.27f, 0.53f);
    glVertex3f(0, 0, 0.39f);
    glVertex3f(0, -0.26f, 0.51f);
    glEnd();
    glPopMatrix();
}

void schools() {
    for (int school = 0; school < 3; ++school) {
        const float direction = school == 1 ? -1.0f : 1.0f;
        for (int member = 0; member < 7; ++member) {
            const float t = phase * direction * 0.44f + member * 0.20f;
            const float xRadius = 2.3f + (member % 3) * 0.41f;
            const float zRadius = 3.0f + (member % 3) * 0.29f;
            const float x = (school == 0 ? -4.6f : school == 1 ? 4.1f : 2.4f) + xRadius * std::cos(t);
            const float z = (school == 0 ? 3.8f : school == 1 ? 0.2f : -6.0f) + zRadius * std::sin(t);
            const float y = -0.97f - school * 0.46f - (member % 3) * 0.20f
                          + 0.22f * std::sin(t * 2 + member);
            const float heading = std::atan2(direction * xRadius * std::sin(t),
                                             direction * zRadius * std::cos(t));
            fish(x, y, z, heading, 0.77f + (member % 4) * 0.10f,
                 phase * 11.5f + member, school == 0);
        }
    }
}

void glass() {
    // Blend only the visible sides, keeping vegetation and fish clear behind the panel.
    glDisable(GL_LIGHTING);
    glEnable(GL_BLEND);
    glDepthMask(GL_FALSE);
    constexpr float edge = pondEdge + 0.02f;
    glColor4f(0.23f, 0.70f, 0.75f, 0.12f);
    glBegin(GL_QUADS);
    if (std::abs(camera.x) > edge) {
        const float x = std::copysign(edge, camera.x);
        glVertex3f(x, -3.15f, -edge); glVertex3f(x, -3.15f, edge);
        glVertex3f(x, 0, edge); glVertex3f(x, 0, -edge);
    }
    if (std::abs(camera.z) > edge) {
        const float z = std::copysign(edge, camera.z);
        glVertex3f(-edge, -3.15f, z); glVertex3f(edge, -3.15f, z);
        glVertex3f(edge, 0, z); glVertex3f(-edge, 0, z);
    }
    glEnd();
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glEnable(GL_LIGHTING);
}

void mapColor(int cell) {
    const Cell& data = survey.map[cell];
    if (!data.count) {
        color(0.25f, 0.39f, 0.43f);
        return;
    }
    int m = survey.metric;
    float value = static_cast<float>(data.total[m] / data.count);
    float t = std::clamp((value - low[m]) / (high[m] - low[m]), 0.0f, 1.0f);
    color(0.12f + 0.86f * t, 0.75f - 0.24f * t, 0.79f - 0.66f * t);
}

void markers() {
    glDisable(GL_LIGHTING);
    color(0.26f, 0.57f, 0.65f);
    glBegin(GL_LINES);
    for (float divider : {-spacing, 0.0f, spacing}) {
        glVertex3f(divider, 0.065f, -10.0f);
        glVertex3f(divider, 0.065f, 10.0f);
        glVertex3f(-10.0f, 0.065f, divider);
        glVertex3f(10.0f, 0.065f, divider);
    }
    glEnd();
    for (int i = 0; i < cellCount; ++i) {
        Point p = point(i);
        const float bob = 0.10f + wave(p.x, p.z);
        mapColor(i);
        ring(p, 0.57f, bob, GL_TRIANGLE_FAN);
        color(0.71f, 0.86f, 0.86f);
        ring(p, 0.57f, bob + 0.002f);
        if (i == survey.selected) {
            const bool inRange = survey.distance() <= captureRadius;
            if (inRange) color(0.37f, 0.96f, 0.71f);
            else color(1, 0.76f, 0.28f);
            glLineWidth(2);
            ring(p, captureRadius, 0.087f);
            glLineWidth(1);
        }
        color(1, 1, 1);
        glRasterPos3f(p.x - 0.17f, bob + 0.065f, p.z + 0.09f);
        for (char ch : label(i)) glutBitmapCharacter(GLUT_BITMAP_HELVETICA_18, ch);
    }
    glEnable(GL_BLEND);
    glDepthMask(GL_FALSE);
    if (survey.remaining > 0) {
        const float progress = 1 - survey.remaining / captureSeconds;
        for (float offset : {0.0f, 0.5f}) {
            const float t = std::fmod(progress * 1.8f + offset, 1.0f);
            glColor4f(0.33f, 0.97f, 0.79f, 0.72f * (1 - t));
            ring(survey.boat, 0.66f + t * 1.9f, 0.105f);
        }
    }
    if (savedPulse > 0 && savedCell >= 0) {
        glColor4f(0.40f, 0.98f, 0.76f, std::min(1.0f, savedPulse));
        ring(point(savedCell), 0.61f + (1.2f - savedPulse) * 0.72f, 0.11f);
    }
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glEnable(GL_LIGHTING);
}

void hull(float offset) {
    const float outline[6][2] = {{0, -1.18f}, {-0.29f, -0.58f}, {-0.29f, 0.86f},
                                 {-0.18f, 1.02f}, {0.18f, 1.02f}, {0.29f, -0.58f}};
    glPushMatrix();
    glTranslatef(offset, 0, 0);
    color(0.52f, 0.79f, 0.76f);
    glBegin(GL_POLYGON);
    glNormal3f(0, 1, 0);
    for (const auto& p : outline) glVertex3f(p[0], 0.25f, p[1]);
    glEnd();
    color(0.11f, 0.52f, 0.53f);
    glBegin(GL_QUADS);
    for (int i = 0; i < 6; ++i) {
        const auto& a = outline[i];
        const auto& b = outline[(i + 1) % 6];
        glNormal3f(a[1] - b[1], 0.35f, b[0] - a[0]);
        glVertex3f(a[0], 0.25f, a[1]);
        glVertex3f(a[0] * 0.72f, -0.18f, a[1] * 0.88f);
        glVertex3f(b[0] * 0.72f, -0.18f, b[1] * 0.88f);
        glVertex3f(b[0], 0.25f, b[1]);
    }
    glEnd();
    glPopMatrix();
}

void boat() {
    glPushMatrix();
    glTranslatef(survey.boat.x, 0.18f + wave(survey.boat.x, survey.boat.z), survey.boat.z);
    glRotatef(-survey.heading * 180 / pi, 0, 1, 0);
    glRotatef(2.5f * std::sin(phase * 2.1f) + roll, 0, 0, 1);
    glRotatef(1.6f * std::sin(phase * 2.6f) + pitch, 1, 0, 0);
    hull(-0.47f);
    hull(0.47f);
    box(0, 0.30f, 0, 1.38f, 0.11f, 1.39f, 0.12f, 0.18f, 0.22f);
    box(0, 0.46f, 0.05f, 0.71f, 0.28f, 0.66f, 0.85f, 0.91f, 0.89f);
    box(0, 0.61f, 0.04f, 0.77f, 0.065f, 0.72f, 0.11f, 0.31f, 0.34f);
    box(0, 0.56f, -0.30f, 0.59f, 0.16f, 0.04f, 0.064f, 0.21f, 0.27f);
    for (float side : {-1.0f, 1.0f}) {
        for (float z : {-0.55f, 0.02f, 0.68f}) {
            box(side * 0.58f, 0.42f, z, 0.05f, 0.24f, 0.05f, 0.64f, 0.75f, 0.72f);
        }
        box(side * 0.58f, 0.52f, 0.06f, 0.038f, 0.045f, 1.28f, 0.68f, 0.82f, 0.78f);
        box(side * 0.47f, 0.265f, -0.29f, 0.37f, 0.035f, 1.01f, 0.94f, 0.57f, 0.18f);
    }
    box(0, 0.53f, -0.287f, 0.58f, 0.11f, 0.03f, 0.07f, 0.36f, 0.48f);
    box(0.23f, 0.76f, 0.18f, 0.045f, 0.35f, 0.045f, 0.23f, 0.29f, 0.32f);
    box(0.23f, 0.94f, 0.18f, 0.16f, 0.055f, 0.11f, 0.29f, 0.85f, 0.78f);
    for (std::size_t i = 0; i < wheelAngle.size(); ++i) {
        float side = i == 0 ? -1.0f : 1.0f;
        // Motor housing, visible metal axle, and eight paddle blades on each side.
        box(side * 0.56f, 0.37f, 0.47f, 0.26f, 0.20f, 0.22f, 0.23f, 0.30f, 0.32f);
        box(side * 0.71f, 0.10f, 0.50f, 0.37f, 0.07f, 0.07f, 0.67f, 0.73f, 0.71f);
        glPushMatrix();
        glTranslatef(side * 0.85f, 0.10f, 0.50f);
        glRotatef(wheelAngle[i], 1, 0, 0);
        for (int blade = 0; blade < 8; ++blade) {
            glPushMatrix();
            glRotatef(blade * 45.0f, 1, 0, 0);
            box(0, 0.153f, 0, 0.063f, 0.31f, 0.045f, 0.28f, 0.37f, 0.38f);
            box(0, 0.315f, 0, 0.28f, 0.11f, 0.047f, 0.99f, 0.68f, 0.22f);
            glPopMatrix();
        }
        glPopMatrix();
    }
    box(0, 0.35f, 0.73f, 0.28f, 0.16f, 0.25f, 0.22f, 0.31f, 0.34f);
    glPushMatrix();
    glTranslatef(0, 0.09f, 0.92f);
    glRotatef(rudder, 0, 1, 0);
    box(0, -0.11f, 0.07f, 0.065f, 0.38f, 0.27f, 0.21f, 0.56f, 0.55f);
    glPopMatrix();
    // Deck electronics: battery, controller/driver enclosure, GPS and SD bay.
    box(-0.38f, 0.42f, 0.31f, 0.24f, 0.14f, 0.36f, 0.24f, 0.32f, 0.47f);
    box(0.37f, 0.41f, 0.22f, 0.20f, 0.12f, 0.23f, 0.25f, 0.48f, 0.37f);
    box(0.37f, 0.48f, 0.22f, 0.11f, 0.034f, 0.13f, 0.06f, 0.10f, 0.13f);
    box(-0.15f, 0.64f, 0.07f, 0.20f, 0.054f, 0.19f, 0.82f, 0.85f, 0.78f);
    box(0, 0.37f, -0.65f, 0.44f, 0.13f, 0.29f, 0.17f, 0.30f, 0.32f);
    for (int sensor = 0; sensor < 3; ++sensor) {
        const float x = (sensor - 1) * 0.19f;
        const float extension = probes[sensor] * (0.62f + sensor * 0.052f);
        const float tipY = 0.20f - extension;
        box(x, 0.29f - extension * 0.5f, -0.70f, 0.046f, 0.17f + extension,
            0.046f, 0.69f, 0.76f, 0.78f);
        const auto& tint = sensorColors[sensor];
        if (sensor == 0) {
            color(tint[0], tint[1], tint[2]);
            ellipsoid(x, tipY, -0.70f, 0.053f, 0.094f, 0.053f);
        } else if (sensor == 1) {
            // Twin jaws leave an optical path between the emitter and receiver.
            for (float jaw : {-0.045f, 0.045f}) {
                box(x + jaw, tipY, -0.70f, 0.034f, 0.15f, 0.10f, tint[0], tint[1], tint[2]);
            }
        } else {
            color(0.72f, 0.79f, 0.84f);
            ellipsoid(x, tipY, -0.70f, 0.039f, 0.11f, 0.039f);
            box(x, tipY + 0.07f, -0.70f, 0.089f, 0.035f, 0.085f, tint[0], tint[1], tint[2]);
        }
    }
    const float lamp = 0.57f + 0.29f * std::sin(phase * (survey.remaining > 0 ? 11 : 3));
    box(0.23f, 0.985f, 0.18f, 0.09f, 0.05f, 0.09f, 0.23f, lamp, 0.46f);
    glPopMatrix();
}

void sensorEffects() {
    if (survey.remaining <= 0) return;
    const float t = captureSeconds - survey.remaining;
    glDisable(GL_LIGHTING);
    glEnable(GL_BLEND);
    glDepthMask(GL_FALSE);
    glPushMatrix();
    glTranslatef(survey.boat.x, 0.18f + wave(survey.boat.x, survey.boat.z), survey.boat.z);
    glRotatef(-survey.heading * 180 / pi, 0, 1, 0);
    for (int sensor = 0; sensor < 3; ++sensor) {
        if (probes[sensor] < 0.66f) continue;
        const Point tip{(sensor - 1) * 0.19f, -0.70f};
        const float y = 0.20f - probes[sensor] * (0.62f + sensor * 0.052f);
        const auto& tint = sensorColors[sensor];
        if (sensor == 0) {
            const float pulse = std::fmod(t * 2.2f, 1.0f);
            glColor4f(tint[0], tint[1], tint[2], 0.86f * (1 - pulse));
            ring(tip, 0.06f + pulse * 0.24f, y);
            ring(tip, 0.04f + pulse * 0.16f, y - 0.06f);
        } else if (sensor == 1) {
            glLineWidth(2);
            glColor4f(tint[0], tint[1], tint[2], 0.55f + 0.32f * std::sin(t * 32));
            glBegin(GL_LINES);
            glVertex3f(tip.x - 0.045f, y, tip.z);
            glVertex3f(tip.x + 0.045f, y, tip.z);
            glVertex3f(tip.x, y, tip.z);
            glVertex3f(tip.x + 0.21f, y - 0.12f, tip.z - 0.22f);
            glEnd();
            glLineWidth(1);
        } else {
            glColor4f(tint[0], tint[1], tint[2], 0.85f);
            for (int ringIndex = 0; ringIndex < 4; ++ringIndex) {
                const float travel = std::fmod(t * 1.6f + ringIndex * 0.25f, 1.0f);
                ring(tip, 0.048f + 0.022f * std::sin(travel * pi), y + travel * 0.27f);
            }
        }
    }
    glPopMatrix();
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glEnable(GL_LIGHTING);
}

void rect(float x, float y, float w, float h) {
    glBegin(GL_QUADS);
    glVertex2f(x, y); glVertex2f(x + w, y);
    glVertex2f(x + w, y + h); glVertex2f(x, y + h);
    glEnd();
}

std::string number(double value, int precision = 2) {
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << std::fixed << std::setprecision(precision) << value;
    return text.str();
}

float uiScale() { return std::min(width / 960.0f, height / 620.0f); }
const char* viewName() {
    switch (view) {
        case View::Overview: return "Overview";
        case View::Chase: return "Follow boat";
        case View::Map: return "Overhead";
        case View::Aquarium: return "Aquarium window";
        case View::Components: return "Boat components";
        case View::Count: break;
    }
    return "";
}

constexpr float phoneTop = 85, phoneWidth = 236;
constexpr float phoneGridTop = 349, gridTile = 49, gridRow = 24;

void roundedRect(float x, float y, float w, float h, float radius) {
    glBegin(GL_TRIANGLE_FAN);
    glVertex2f(x + w / 2, y + h / 2);
    for (int corner = 0; corner <= 4; ++corner) {
        const int c = corner % 4;
        const float cx = x + (c == 0 || c == 3 ? w - radius : radius);
        const float cy = y + (c <= 1 ? h - radius : radius);
        for (int segment = 0; segment <= 8; ++segment) {
            const float angle = (c + segment / 8.0f) * pi / 2;
            glVertex2f(cx + std::cos(angle) * radius, cy + std::sin(angle) * radius);
        }
    }
    glEnd();
}

void phonePanel(float edge) {
    const float x = edge - 249;
    color(0.105f, 0.14f, 0.17f);
    roundedRect(x - 3, phoneTop - 2, phoneWidth + 6, 472, 23);
    color(0.024f, 0.049f, 0.069f);
    roundedRect(x, phoneTop, phoneWidth, 468, 21);
    color(0.09f, 0.15f, 0.18f);
    roundedRect(x + 8, phoneTop + 8, 220, 452, 16);
    color(0.03f, 0.053f, 0.071f);
    roundedRect(x + 83, 94, 70, 10, 5);
    roundedRect(x + 78, 541, 80, 4, 2);

    const bool linked = !pondPath.empty();
    const bool online = !linked || (remoteAlive && remote.connected);
    color(0.42f, 0.92f, 0.85f);
    drawText(x + 20, 126, "AquaMapper", GLUT_BITMAP_HELVETICA_18);
    color(0.77f, 0.86f, 0.90f);
    drawText(x + 20, 144, linked ? (online ? "Dashboard telemetry  /  Live" : "Dashboard  /  Offline")
                                : "Boat monitor  /  Local simulator", GLUT_BITMAP_HELVETICA_12);

    const std::array<float, 3> missing{-999, -999, -999};
    const auto values = linked ? (online ? remote.readings : missing)
        : (survey.samples.empty() ? missing : survey.samples.back().values);
    const char* sensorNames[] = {"pH electrode", "Optical turbidity", "Water temperature"};
    const char* sensorUnits[] = {" pH", "% rel.", " C"};
    for (int sensor = 0; sensor < 3; ++sensor) {
        const float y = 158 + sensor * 49.0f;
        color(0.057f, 0.104f, 0.129f);
        roundedRect(x + 17, y, 202, 42, 6);
        const auto& tint = sensorColors[sensor];
        color(tint[0], tint[1], tint[2]);
        roundedRect(x + 21, y + 8, 3, 26, 1.5f);
        drawText(x + 31, y + 16, sensorNames[sensor], GLUT_BITMAP_HELVETICA_12);
        const bool measuring = survey.remaining > 0 && probes[sensor] > 0.66f;
        drawText(x + 31, y + 34, measuring ? "Measuring..." :
             values[sensor] > -900 ? number(values[sensor]) + sensorUnits[sensor] : "--");
        if (measuring) {
            const float flash = 0.5f + 0.5f * std::sin(phase * (9 + sensor * 4));
            rect(x + 194, y + 12, 4, 12 + flash * 11);
            rect(x + 202, y + 15, 4, 10 + (1 - flash) * 10);
        }
    }
    color(0.72f, 0.85f, 0.88f);
    drawText(x + 20, 324, "Target " + label(survey.selected) + "  /  " +
             number(survey.distance(), 1) + " m", GLUT_BITMAP_HELVETICA_12);
    color(0.52f, 0.72f, 0.77f);
    drawText(x + 20, 341, linked ? "Recent captures" : metrics[survey.metric], GLUT_BITMAP_HELVETICA_12);
    for (int i = 0; i < cellCount; ++i) {
        const float tileX = x + 20 + (i % gridSide) * gridTile;
        const float tileY = phoneGridTop + (i / gridSide) * gridRow;
        if (i == survey.selected) {
            color(0.97f, 0.70f, 0.34f);
            roundedRect(tileX - 1, tileY - 1, 45, 21, 5);
        }
        if (linked && remoteVisited[i]) color(0.25f, 0.69f, 0.55f);
        else mapColor(i);
        roundedRect(tileX, tileY, 43, 19, 4);
        if (survey.map[i].count || (linked && remoteVisited[i])) color(0.02f, 0.08f, 0.10f);
        else color(0.9f, 0.96f, 0.97f);
        drawText(tileX + 13, tileY + 14, label(i), GLUT_BITMAP_HELVETICA_12);
    }
    const auto captures = linked ? remote.samples : static_cast<long long>(survey.samples.size());
    color(0.77f, 0.87f, 0.89f);
    const std::string pass = !linked && pilot.continuous
        ? "  |  Pass " + std::to_string(pilot.completedPasses + (pilot.review > 0 ? 0 : 1)) : "";
    drawText(x + 20, 471, "Captures: " + std::to_string(captures) + pass, GLUT_BITMAP_HELVETICA_12);
    const float leftPower = std::clamp(motorInput.throttle + motorInput.steering * 0.55f, -1.0f, 1.0f);
    const float rightPower = std::clamp(motorInput.throttle - motorInput.steering * 0.55f, -1.0f, 1.0f);
    drawText(x + 20, 492, "Motor L " + number(leftPower * 100, 0) + "%  /  R " +
             number(rightPower * 100, 0) + "%", GLUT_BITMAP_HELVETICA_12);
    drawText(x + 20, 511, "Rudder " + number(-rudder, 0) + " deg    GPS " +
             number(survey.boat.x, 1) + ", " + number(survey.boat.z, 1), GLUT_BITMAP_HELVETICA_12);
}

void results(float uiWidth, float uiHeight) {
    const float x = (uiWidth - 688) * 0.5f, y = (uiHeight - 425) * 0.5f;
    glEnable(GL_BLEND);
    glColor4f(0.025f, 0.047f, 0.065f, 0.78f);
    rect(0, 0, uiWidth, uiHeight);
    glDisable(GL_BLEND);
    color(0.065f, 0.12f, 0.16f);
    rect(x, y, 688, 425);
    color(0.29f, 0.86f, 0.81f);
    rect(x, y, 688, 2);
    drawText(x + 24, y + 36, pilot.review > 0 ? "Pass " + std::to_string(pilot.completedPasses) + " complete"
                                            : "Survey results", GLUT_BITMAP_HELVETICA_18);
    color(0.76f, 0.86f, 0.89f);
    drawText(x + 24, y + 61, std::to_string(survey.coverage()) + " of 16 points   |   " +
             std::to_string(survey.samples.size()) + " simulated readings");
    drawText(x + 24, y + 94, "Point");
    drawText(x + 106, y + 94, "Samples");
    drawText(x + 209, y + 94, "Mean pH");
    drawText(x + 315, y + 94, "Mean relative turbidity");
    drawText(x + 549, y + 94, "Mean temp.");
    for (int i = 0; i < cellCount; ++i) {
        const float row = y + 105 + i * 17.2f;
        const Cell& cell = survey.map[i];
        if (i % 2 == 0) {
            color(0.09f, 0.16f, 0.20f);
            rect(x + 16, row, 656, 17.2f);
        }
        color(0.84f, 0.93f, 0.94f);
        drawText(x + 24, row + 13, label(i));
        drawText(x + 106, row + 13, std::to_string(cell.count));
        drawText(x + 209, row + 13, cell.count ? number(cell.total[0] / cell.count) : "--");
        drawText(x + 315, row + 13, cell.count ? number(cell.total[1] / cell.count) + "%" : "--");
        drawText(x + 549, row + 13, cell.count ? number(cell.total[2] / cell.count) + " C" : "--");
    }
    color(0.41f, 0.88f, 0.83f);
    drawText(x + 24, y + 404, pilot.review > 0 ? "Next pass in " + number(std::ceil(pilot.review), 0) + " s"
                                              : "Tab  Back to pond      E  Export CSV");
    drawText(x + 355, y + 404, exportStatus, GLUT_BITMAP_HELVETICA_12);
}

struct HitBox {
    float x, y, w, h;
    bool contains(float px, float py) const {
        return px >= x && px < x + w && py >= y && py < y + h;
    }
};

void uiButton(HitBox box, const std::string& title, bool active = false) {
    if (active) color(0.16f, 0.60f, 0.56f);
    else color(0.086f, 0.158f, 0.188f);
    roundedRect(box.x, box.y, box.w, box.h, 5);
    color(0.90f, 0.97f, 0.98f);
    drawText(box.x + 8, box.y + box.h * 0.67f, title, GLUT_BITMAP_HELVETICA_12);
}

constexpr const char* navTitles[] = {"Pond", "Cockpit", "Map", "Underwater", "Boat", "Mission", "Results"};
constexpr std::size_t navCount = sizeof(navTitles) / sizeof(navTitles[0]);
HitBox navBox(std::size_t i) { return {24 + i * 90.0f, 80, 83, 27}; }
HitBox missionButton() { return {40, 206, 104, 24}; }

HitBox padBox(std::size_t i, float h) {
    constexpr int positions[4][2] = {{1, 0}, {0, 1}, {1, 1}, {2, 1}};
    return {24 + positions[i][0] * 44.0f, h - 165 + positions[i][1] * 30.0f, 40, 26};
}

HitBox sampleButton(float h) { return {169, h - 136, 102, 27}; }

void cockpitControls(float h) {
    const bool linked = !pondPath.empty();
    const float inputs[] = {motorInput.throttle, -motorInput.steering,
                            -motorInput.throttle, motorInput.steering};
    constexpr const char* labels[] = {"Up", "Left", "Down", "Right"};
    for (std::size_t i = 0; i < 4; ++i) uiButton(padBox(i, h), labels[i], inputs[i] > 0.02f);
    if (!linked) {
        const bool ready = !pilot.active && survey.remaining <= 0 && survey.distance() <= captureRadius;
        uiButton(sampleButton(h), "Take sample", ready);
    }
}

void missionPanel() {
    color(0.043f, 0.105f, 0.138f);
    roundedRect(24, 118, 266, 120, 9);
    color(0.47f, 0.91f, 0.85f);
    drawText(40, 145, "Pilot practice", GLUT_BITMAP_HELVETICA_18);
    color(0.84f, 0.93f, 0.94f);
    drawText(40, 168, std::to_string(practice.completed) + "/4 stations  |  D2 C2 C3 B3", GLUT_BITMAP_HELVETICA_12);
    const char* action = practice.active ? (survey.remaining > 0 ? "Sampling in progress" :
        survey.distance() <= captureRadius ? "Release controls, then sample" : "Follow the highlighted sampling ring") :
        practice.completed == practice.route.size() ? "Mission complete. Readings saved in Results." : "Drive and sample at each station.";
    drawText(40, 189, action, GLUT_BITMAP_HELVETICA_12);
    uiButton(missionButton(), practice.active ? "End mission" : "Start mission", !practice.active);
}

void hud() {
    glDisable(GL_LIGHTING);
    glDisable(GL_DEPTH_TEST);
    glViewport(0, 0, width, height);
    const float uiWidth = width / uiScale(), uiHeight = height / uiScale();
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, uiWidth, uiHeight, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    color(0.043f, 0.085f, 0.118f);
    rect(0, 0, uiWidth, 70);
    rect(0, uiHeight - 86, uiWidth, 86);
    color(0.42f, 0.92f, 0.87f);
    drawText(24, 31, "AquaMapper 3D", GLUT_BITMAP_HELVETICA_18);
    color(0.77f, 0.86f, 0.90f);
    drawText(24, 53, "Clearwater pond  /  Simulation");
    drawText(uiWidth - 232, 31, viewName());
    drawText(uiWidth - 232, 53, !pondPath.empty() ? (remoteAlive && remote.connected
        ? "Dashboard linked" : "Dashboard offline") : pilot.active ? "Guided pilot active" : "Manual pilot");
    phonePanel(uiWidth);
    color(0.90f, 0.96f, 0.97f);
    drawText(24, uiHeight - 57, logFailed ? "Auto-log unavailable. Press E to save readings."
                                           : survey.status, GLUT_BITMAP_HELVETICA_18);
    if (controls) {
        color(0.76f, 0.86f, 0.88f);
        drawText(24, uiHeight - 34, !pondPath.empty()
            ? "Drive with the arrow keys in the AquaMapping website."
            : "WASD / arrows  Pilot     Click map  Target     Space  Sample     G  Guided survey     X  Cancel");
        drawText(24, uiHeight - 13, !pondPath.empty() ? "C  Camera     V  Aquarium     B  Components     H  Help     Esc  Quit"
            : "F  Showcase     P  Mission     V  Aquarium     C  Camera     Tab  Results     E  Export");
    }
    if (survey.remaining > 0) {
        color(0.42f, 0.92f, 0.87f);
        rect(0, uiHeight - 88, uiWidth * (1 - survey.remaining / captureSeconds), 3);
    }
    if (showingResults || pilot.review > 0) results(uiWidth, uiHeight);
    else {
        if (missionOpen) missionPanel();
        if (controls && (view == View::Chase || missionOpen)) cockpitControls(uiHeight);
    }
    const std::size_t tabs = pondPath.empty() ? navCount : navCount - 2;
    for (std::size_t i = 0; i < tabs; ++i) {
        const bool active = i < 5 ? !showingResults && !missionOpen && i == static_cast<std::size_t>(view)
                                  : i == 5 ? missionOpen : showingResults;
        uiButton(navBox(i), navTitles[i], active);
    }
}

void backdrop() {
    glDisable(GL_LIGHTING);
    glDisable(GL_DEPTH_TEST);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glBegin(GL_QUADS);
    color(0.10f, 0.18f, 0.23f);
    glVertex2f(-1, -1); glVertex2f(1, -1);
    color(0.23f, 0.34f, 0.40f);
    glVertex2f(1, 1); glVertex2f(-1, 1);
    glEnd();
}

void display() {
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glViewport(0, 0, width, height);
    backdrop();
    const int sceneWidth = std::max(1, width - static_cast<int>(250 * uiScale()));
    const int sceneHeight = std::max(1, height - static_cast<int>(156 * uiScale()));
    glViewport(0, static_cast<int>(86 * uiScale()), sceneWidth, sceneHeight);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_LIGHTING);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluPerspective(46, static_cast<double>(sceneWidth) / sceneHeight, 0.2, 90);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    gluLookAt(camera.x, camera.y, camera.z, camera.targetX, camera.targetY,
              camera.targetZ, 0, 1, 0);
    const GLfloat light[] = {-5, 12, 8, 0};
    glLightfv(GL_LIGHT0, GL_POSITION, light);
    tank();
    lakebed();
    schools();
    boat();
    sensorEffects();
    water();
    glass();
    drawWake();
    markers();
    hud();
    const auto error = (smoke || demoTest) ? glGetError() : GL_NO_ERROR;
    glutSwapBuffers();
    if (error != GL_NO_ERROR) {
        std::cerr << "OpenGL error: " << error << '\n';
        std::exit(EXIT_FAILURE);
    }
    if (smoke && ++smokeFrames == 20) std::exit(EXIT_SUCCESS);
    if (demoTest && !pilot.active) {
        const bool complete = showingResults && survey.coverage() == cellCount && survey.samples.size() == cellCount;
        std::cout << (complete ? "Rendered a complete 16-point survey and results.\n"
                              : "The graphical survey did not complete.\n");
        std::exit(complete ? EXIT_SUCCESS : EXIT_FAILURE);
    }
}

void resize(int w, int h) {
    width = std::max(1, w);
    height = std::max(1, h);
}

float throttle() { return (keys['w'] || up || heldPad == 0) - (keys['s'] || down || heldPad == 2); }
float steering() { return (keys['d'] || right || heldPad == 3) - (keys['a'] || left || heldPad == 1); }

void selectTarget(int cell) {
    if (!pondPath.empty() || pilot.active || showcaseIntro > 0 || showingResults || survey.remaining > 0 || practice.active) return;
    survey.selected = cell;
    survey.status = "Target " + label(cell) + " selected.";
}

void setView(View next) {
    view = next;
    showcase = false;
    heldPad = -1;
}

void beginManualCapture() {
    if (!pilot.active && showcaseIntro <= 0 && !showingResults) {
        survey.begin(throttle() != 0 || steering() != 0);
    }
}

void toggleMissionView() {
    missionOpen = !missionOpen;
    showingResults = false;
    if (missionOpen) setView(View::Chase);
}

void togglePractice() {
    if (practice.active) {
        practice.active = false;
        survey.cancel();
        survey.status = "Practice mission ended.";
    } else if (survey.remaining <= 0) {
        if (pilot.active) pilot.stop(survey);
        showcaseIntro = 0;
        practice.start(survey);
        setView(View::Chase);
    }
}

void mouse(int button, int state, int x, int y) {
    if (button != GLUT_LEFT_BUTTON) return;
    if (state == GLUT_UP) {
        heldPad = -1;
        return;
    }
    const float scale = uiScale();
    const float mx = x / scale, my = y / scale, h = height / scale;
    const std::size_t tabs = pondPath.empty() ? navCount : navCount - 2;
    for (std::size_t i = 0; i < tabs; ++i) {
        if (!navBox(i).contains(mx, my)) continue;
        if (i < 5) {
            showingResults = missionOpen = false;
            setView(static_cast<View>(i));
        } else if (i == 5) toggleMissionView();
        else {
            missionOpen = false;
            showingResults = !showingResults;
            heldPad = -1;
        }
        return;
    }
    if (!pondPath.empty() || showingResults || pilot.review > 0) return;
    if (missionOpen && missionButton().contains(mx, my)) {
        togglePractice();
        return;
    }
    if (controls && (view == View::Chase || missionOpen)) {
        if (sampleButton(h).contains(mx, my)) {
            beginManualCapture();
            return;
        }
        for (std::size_t i = 0; i < 4; ++i) {
            if (!padBox(i, h).contains(mx, my)) continue;
            if (pilot.active) pilot.stop(survey);
            showcase = false;
            showcaseIntro = 0;
            heldPad = static_cast<int>(i);
            return;
        }
    }
    const float localX = (x - width) / scale + 229;
    const float localY = y / scale - phoneGridTop;
    if (localX < 0 || localX >= gridTile * gridSide || localY < 0 || localY >= gridRow * gridSide) return;
    const int column = static_cast<int>(localX / gridTile);
    const int row = static_cast<int>(localY / gridRow);
    if (localX - column * gridTile < 43 && localY - row * gridRow < 19) selectTarget(row * gridSide + column);
}

void logContinuousSamples() {
    if (continuousPath.empty()) {
        using namespace std::chrono;
        continuousPath = "AquaMapper_continuous_" + std::to_string(duration_cast<milliseconds>(
            system_clock::now().time_since_epoch()).count()) + ".csv";
    }
    if (logFailed || loggedSamples == survey.samples.size()) return;
    std::ofstream output(continuousPath, loggedSamples == 0 ? std::ios::trunc : std::ios::app);
    survey.csv(output, loggedSamples);
    output.close();
    if (output) loggedSamples = survey.samples.size();
    else {
        logFailed = true;
        exportStatus = "Auto-log unavailable. Press E to save manually.";
    }
}

void keyDown(unsigned char key, int, int) {
    if (key >= 'A' && key <= 'Z') key += 'a' - 'A';
    if (key == 27) std::exit(EXIT_SUCCESS);
    if (key == 'c') setView(static_cast<View>((static_cast<int>(view) + 1) % static_cast<int>(View::Count)));
    if (key == 'v') setView(View::Aquarium);
    if (key == 'b') setView(View::Components);
    if (key == 'h') controls = !controls;
    if (!pondPath.empty()) return;
    if ((key == 'w' || key == 'a' || key == 's' || key == 'd') && pilot.active) {
        pilot.stop(survey);
        showcase = false;
    }
    keys[key] = true;
    if (key >= '1' && key <= '9') selectTarget(key - '1');
    switch (key) {
        case 9: showingResults = !showingResults; heldPad = -1; break;
        case 'p': toggleMissionView(); break;
        case ' ': beginManualCapture(); break;
        case 'f':
            if (!practice.active && !pilot.active && survey.remaining <= 0 && showcaseIntro <= 0) {
                showingResults = false;
                showcase = true;
                if (pilot.continuous) pilot.active = true;
                else {
                    pilot.continuous = true;
                    showcaseIntro = 4.0f;
                    view = View::Aquarium;
                }
            }
            break;
        case 'g':
            if (practice.active) break;
            missionOpen = false;
            showcaseIntro = 0;
            showcase = false;
            if (pilot.active) {
                pilot.stop(survey);
            } else if (survey.coverage() == cellCount) {
                showingResults = true;
                survey.status = "All 16 points surveyed. Press E to export.";
            } else if (survey.remaining > 0) {
                survey.status = "Finish or cancel the capture before starting the guided survey.";
            } else {
                pilot.continuous = false;
                pilot.active = true;
                showingResults = false;
            }
            break;
        case 'x':
            if (showcaseIntro > 0) {
                showcaseIntro = 0;
                survey.status = "Showcase stopped.";
            }
            showcase = false;
            if (pilot.active) pilot.stop(survey);
            else survey.cancel();
            break;
        case 'm': survey.metric = (survey.metric + 1) % 3; break;
        case 'e': {
            if (survey.samples.empty()) {
                exportStatus = "Collect a sample before exporting.";
                survey.status = exportStatus;
                break;
            }
            std::ofstream output("AquaMapper_samples.csv");
            survey.csv(output);
            output.close();
            exportStatus = output ? "Exported AquaMapper_samples.csv."
                                  : "Could not write AquaMapper_samples.csv.";
            survey.status = exportStatus;
            break;
        }
    }
}

void keyUp(unsigned char key, int, int) {
    if (key >= 'A' && key <= 'Z') key += 'a' - 'A';
    keys[key] = false;
}

void setArrow(int key, bool pressed) {
    switch (key) {
        case GLUT_KEY_LEFT: left = pressed; break;
        case GLUT_KEY_RIGHT: right = pressed; break;
        case GLUT_KEY_UP: up = pressed; break;
        case GLUT_KEY_DOWN: down = pressed; break;
    }
}

void arrowDown(int key, int, int) {
    if (pilot.active && (key == GLUT_KEY_LEFT || key == GLUT_KEY_RIGHT ||
                         key == GLUT_KEY_UP || key == GLUT_KEY_DOWN)) {
        pilot.stop(survey);
        showcase = false;
    }
    setArrow(key, true);
}
void arrowUp(int key, int, int) { setArrow(key, false); }

void step(float dt) {
    phase += dt;
    const Point before = survey.boat;
    if (!pondPath.empty()) {
        const Drive drive = followDashboard(dt);
        updateEffects(drive, before, dt);
        updateCamera(dt);
        return;
    }
    if (showcaseIntro > 0) {
        showcaseIntro = std::max(0.0f, showcaseIntro - dt);
        if (showcaseIntro <= 0) {
            view = View::Overview;
            pilot.active = true;
        } else {
            survey.status = "Showcase opens with the underwater ecosystem.";
            updateEffects({}, before, dt);
            updateCamera(dt);
            return;
        }
    }
    const bool wasGuided = pilot.active;
    const std::size_t previousCount = survey.samples.size();
    Drive drive = pilot.update(survey, dt);
    if (!wasGuided && !showingResults && survey.remaining <= 0) drive = {throttle(), steering()};
    survey.move(drive.throttle, drive.steering, dt);
    survey.tick(dt);
    updateEffects(drive, before, dt);
    updateCamera(dt);
    if (survey.samples.size() != previousCount) {
        pilot.sampleTaken();
        if (pilot.active && pilot.continuous) logContinuousSamples();
        savedCell = survey.samples.back().cell;
        savedPulse = 1.2f;
        practice.captureSaved(survey);
        if (demoTest || showcase) {
            constexpr View shots[] = {View::Overview, View::Components, View::Chase, View::Map, View::Aquarium};
            view = shots[survey.samples.size() % 5];
        }
    }
    if (wasGuided && !pilot.active && survey.coverage() == cellCount) showingResults = true;
}

void timer(int) {
    auto now = std::chrono::steady_clock::now();
    float dt = std::min(0.05f, std::chrono::duration<float>(now - lastFrame).count());
    lastFrame = now;
    if (demoTest) {
        for (int i = 0; i < 8; ++i) step(1.0f / 30.0f);
        if (phase > tourTimeout) std::exit(EXIT_FAILURE);
    } else {
        step(dt);
    }
    glutPostRedisplay();
    glutTimerFunc(demoTest ? 1 : 16, timer, 0);
}

void entry(int state) {
    if (state == GLUT_LEFT) {
        std::fill(std::begin(keys), std::end(keys), false);
        left = right = up = down = false;
        heldPad = -1;
    }
}
#endif
} // namespace

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--self-test") {
        bool ok = selfTest();
        std::cout << (ok ? "Survey tests passed.\n" : "Survey test failed.\n");
        return ok ? EXIT_SUCCESS : EXIT_FAILURE;
    }
#ifdef AQUAMAPPER_HEADLESS
    std::cerr << "This build supports --self-test only.\n";
    return EXIT_FAILURE;
#else
    smoke = argc == 2 && std::string(argv[1]) == "--smoke-test";
    demoTest = argc == 2 && std::string(argv[1]) == "--demo-test";
    if (argc == 3 && std::string(argv[1]) == "--dashboard") {
        pondPath = argv[2];
        argc = 1;
        survey.status = "Waiting for the AquaMapping pond feed.";
    }
    if (smoke || demoTest) argc = 1;
    pilot.active = demoTest;
    if (argc != 1) {
        std::cerr << "Usage: aquamapper [--self-test | --smoke-test | --demo-test | --dashboard FRAME]\n";
        return EXIT_FAILURE;
    }
    glutInit(&argc, argv);
    glutInitDisplayMode(GLUT_RGB | GLUT_DOUBLE | GLUT_DEPTH);
    glutInitWindowSize(width, height);
    glutCreateWindow("AquaMapper 3D | Clearwater Pond");
    glClearColor(0.10f, 0.17f, 0.21f, 1);
    glEnable(GL_LIGHT0);
    glEnable(GL_COLOR_MATERIAL);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_NORMALIZE);
    const GLfloat ambient[] = {0.36f, 0.36f, 0.36f, 1};
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, ambient);
    glutIgnoreKeyRepeat(1);
    glutDisplayFunc(display);
    glutReshapeFunc(resize);
    glutKeyboardFunc(keyDown);
    glutMouseFunc(mouse);
    glutKeyboardUpFunc(keyUp);
    glutSpecialFunc(arrowDown);
    glutSpecialUpFunc(arrowUp);
    glutEntryFunc(entry);
    lastFrame = std::chrono::steady_clock::now();
    glutTimerFunc(demoTest ? 1 : 16, timer, 0);
    glutMainLoop();
    return EXIT_SUCCESS;
#endif
}

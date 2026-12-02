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
constexpr float boatLimit = 6.95f;
constexpr float captureSeconds = 1.4f;
constexpr float captureRadius = 1.45f;
constexpr const char* metrics[] = {"pH", "Relative turbidity (%)", "Temperature (C)"};
constexpr float low[] = {7.20f, 18.0f, 26.80f};
constexpr float high[] = {7.55f, 31.0f, 28.05f};

struct Point { float x, z; };
struct Sample { int cell; std::array<float, 3> values; };
struct Cell {
    int count = 0;
    std::array<double, 3> total{};
};

Point point(int cell) { return {(cell % 3 - 1) * spacing, (cell / 3 - 1) * spacing}; }
std::string label(int cell) {
    return std::string{char('A' + cell / 3), char('1' + cell % 3)};
}

struct Survey {
    Point boat{0, 6.8f};
    float heading = 0;
    float remaining = 0;
    int selected = 7;
    int metric = 0;
    std::array<Cell, 9> map{};
    std::vector<Sample> samples;
    std::string status = "Pilot to C2 to collect your first sample.";

    void move(float throttle, float steering, float dt) {
        if (remaining > 0) return;
        heading = std::remainder(heading + steering * 1.75f * dt, 2 * pi);
        boat.x = std::clamp(boat.x + std::sin(heading) * throttle * 3.6f * dt, -boatLimit, boatLimit);
        boat.z = std::clamp(boat.z - std::cos(heading) * throttle * 3.6f * dt, -boatLimit, boatLimit);
    }

    void begin(bool driving) {
        if (remaining > 0) return;
        const Point target = point(selected);
        if (driving || std::hypot(boat.x - target.x, boat.z - target.z) > captureRadius) {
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

    void csv(std::ostream& output) const {
        output.imbue(std::locale::classic());
        output << "sample,cell,ph,relative_turbidity_percent,temperature_c,source\n";
        output << std::fixed << std::setprecision(2);
        for (std::size_t i = 0; i < samples.size(); ++i) {
            const Sample& item = samples[i];
            output << i + 1 << ',' << label(item.cell);
            for (float value : item.values) output << ',' << value;
            output << ",SIMULATION\n";
        }
    }
};

bool selfTest() {
    Survey test;
    test.selected = 0;
    test.begin(false);
    if (test.remaining > 0) return false;
    test.selected = 7;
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
    if (test.samples.size() != 2 || test.map[7].count != 2) return false;
    const double expected = (test.samples[0].values[0] + test.samples[1].values[0]) / 2.0;
    if (std::abs(test.map[7].total[0] / 2 - expected) > 0.00001) return false;
    std::ostringstream csv;
    test.csv(csv);
    if (csv.str().find("1,C2,7.38,28.20,27.68,SIMULATION") == std::string::npos) return false;
    test.move(1, 0, 100);
    return test.boat.z == -boatLimit;
}

#ifndef AQUAMAPPER_HEADLESS
Survey survey;
int width = 1200, height = 760;
bool keys[256]{};
bool chase = false, controls = true;
bool left = false, right = false, up = false, down = false;
float phase = 0;
std::chrono::steady_clock::time_point lastFrame;
int smokeFrames = 0;
bool smoke = false;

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
    constexpr int steps = 64;
    float step = 16.4f / steps;
    glNormal3f(0, 1, 0);
    for (int row = 0; row < steps; ++row) {
        float z = -8.2f + row * step;
        glBegin(GL_QUAD_STRIP);
        for (int col = 0; col <= steps; ++col) {
            float x = -8.2f + col * step;
            for (float edge : {z, z + step}) {
                float shimmer = wave(x, edge);
                color(0.035f, 0.31f + shimmer * 1.6f, 0.43f + shimmer * 1.8f);
                glVertex3f(x, shimmer, edge);
            }
        }
        glEnd();
    }
}

void tank() {
    box(0, -0.6f, 0, 60, 0.3f, 60, 0.14f, 0.22f, 0.25f);
    box(0, -0.32f, 0, 17.1f, 0.45f, 17.1f, 0.22f, 0.31f, 0.33f);
    for (float edge : {-8.35f, 8.35f}) {
        box(edge, 0.06f, 0, 0.35f, 0.5f, 17, 0.46f, 0.55f, 0.54f);
        box(0, 0.06f, edge, 17, 0.5f, 0.35f, 0.46f, 0.55f, 0.54f);
        for (float offset : {-6.5f, -3.25f, 0.0f, 3.25f, 6.5f}) {
            box(edge, 0.326f, offset, 0.32f, 0.035f, 0.48f, 0.88f, 0.61f, 0.17f);
            box(offset, 0.326f, edge, 0.48f, 0.035f, 0.32f, 0.88f, 0.61f, 0.17f);
        }
    }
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
    for (float divider : {-spacing / 2, spacing / 2}) {
        glVertex3f(divider, 0.065f, -7.5f);
        glVertex3f(divider, 0.065f, 7.5f);
        glVertex3f(-7.5f, 0.065f, divider);
        glVertex3f(7.5f, 0.065f, divider);
    }
    glEnd();
    for (int i = 0; i < 9; ++i) {
        Point p = point(i);
        mapColor(i);
        glBegin(GL_TRIANGLE_FAN);
        glVertex3f(p.x, 0.085f, p.z);
        for (int j = 0; j <= 40; ++j) {
            float a = j * 2 * pi / 40;
            glVertex3f(p.x + 0.63f * std::cos(a), 0.085f, p.z + 0.63f * std::sin(a));
        }
        glEnd();
        if (i == survey.selected) {
            color(1, 0.83f, 0.36f);
            glLineWidth(2);
            glBegin(GL_LINE_LOOP);
            for (int j = 0; j < 60; ++j) {
                float a = j * 2 * pi / 60;
                glVertex3f(p.x + captureRadius * std::cos(a), 0.093f,
                           p.z + captureRadius * std::sin(a));
            }
            glEnd();
            glLineWidth(1);
        }
        color(1, 1, 1);
        glRasterPos3f(p.x - 0.18f, 0.12f, p.z);
        for (char ch : label(i)) glutBitmapCharacter(GLUT_BITMAP_HELVETICA_18, ch);
    }
    glEnable(GL_LIGHTING);
}

void hull(float offset) {
    const float outline[6][2] = {{0, -1.18f}, {-0.29f, -0.58f}, {-0.29f, 0.86f},
                                 {-0.18f, 1.02f}, {0.18f, 1.02f}, {0.29f, -0.58f}};
    glPushMatrix();
    glTranslatef(offset, 0, 0);
    color(0.96f, 0.49f, 0.13f);
    glBegin(GL_POLYGON);
    glNormal3f(0, 1, 0);
    for (const auto& p : outline) glVertex3f(p[0], 0.25f, p[1]);
    glEnd();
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
    glRotatef(2.5f * std::sin(phase * 2.1f), 0, 0, 1);
    hull(-0.47f);
    hull(0.47f);
    box(0, 0.30f, 0, 1.38f, 0.11f, 1.39f, 0.12f, 0.18f, 0.22f);
    box(0, 0.48f, 0.05f, 0.71f, 0.27f, 0.66f, 0.77f, 0.83f, 0.83f);
    box(0, 0.53f, -0.287f, 0.58f, 0.11f, 0.03f, 0.07f, 0.36f, 0.48f);
    box(0.23f, 0.76f, 0.18f, 0.045f, 0.35f, 0.045f, 0.23f, 0.29f, 0.32f);
    box(0.23f, 0.94f, 0.18f, 0.16f, 0.055f, 0.11f, 0.29f, 0.85f, 0.78f);
    box(-0.47f, 0.04f, 0.99f, 0.18f, 0.24f, 0.23f, 0.15f, 0.19f, 0.23f);
    box(0.47f, 0.04f, 0.99f, 0.18f, 0.24f, 0.23f, 0.15f, 0.19f, 0.23f);
    float drop = survey.remaining > 0 ? std::min(1.0f, (captureSeconds - survey.remaining) * 4) : 0;
    box(0, 0.28f - drop * 0.23f, -0.70f, 0.09f, 0.20f + drop * 0.42f,
        0.09f, 0.32f, 0.92f, 0.78f);
    glPopMatrix();
}

void rect(float x, float y, float w, float h) {
    glBegin(GL_QUADS);
    glVertex2f(x, y); glVertex2f(x + w, y);
    glVertex2f(x + w, y + h); glVertex2f(x, y + h);
    glEnd();
}

void hud() {
    glDisable(GL_LIGHTING);
    glDisable(GL_DEPTH_TEST);
    glViewport(0, 0, width, height);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, width, height, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    color(0.055f, 0.10f, 0.14f);
    rect(0, 0, width, 72);
    rect(0, height - 76, width, 76);
    rect(width - 244, 91, 224, 240);
    color(0.42f, 0.92f, 0.87f);
    drawText(24, 32, "AquaMapper 3D", GLUT_BITMAP_HELVETICA_18);
    drawText(width - 226, 119, "WATER QUALITY MAP");
    color(0.84f, 0.91f, 0.93f);
    drawText(24, 54, "Training Tank | Simulated survey");
    drawText(width - 226, 143, metrics[survey.metric]);
    for (int i = 0; i < 9; ++i) {
        float x = width - 226 + (i % 3) * 66.0f;
        float y = 157 + (i / 3) * 45.0f;
        if (i == survey.selected) {
            color(1, 0.83f, 0.36f);
            rect(x - 2, y - 2, 64, 43);
        }
        mapColor(i);
        rect(x, y, 60, 39);
        color(0.04f, 0.08f, 0.10f);
        drawText(x + 6, y + 14, label(i), GLUT_BITMAP_HELVETICA_12);
        const auto& cell = survey.map[i];
        std::ostringstream value;
        if (cell.count) value << std::fixed << std::setprecision(2)
                              << cell.total[survey.metric] / cell.count;
        else value << "--";
        drawText(x + 6, y + 31, value.str(), GLUT_BITMAP_HELVETICA_12);
    }
    color(0.84f, 0.91f, 0.93f);
    drawText(width - 226, 312, label(survey.selected) + " samples " +
        std::to_string(survey.map[survey.selected].count) +
        " / " + std::to_string(survey.samples.size()) + " total");
    drawText(24, height - 52, survey.status, GLUT_BITMAP_HELVETICA_18);
    if (controls) {
        drawText(24, height - 31, "WASD / arrows  Pilot    1-9  Target    Space  Sample    X  Cancel",
                 GLUT_BITMAP_HELVETICA_12);
        drawText(24, height - 12, "M  Map metric    C  Camera    E  Export CSV    H  Help    Esc  Quit",
                 GLUT_BITMAP_HELVETICA_12);
    }
    if (survey.remaining > 0) {
        color(0.42f, 0.92f, 0.87f);
        rect(0, height - 78, width * (1 - survey.remaining / captureSeconds), 3);
    }
}

void display() {
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    int sceneWidth = width > 850 ? width - 230 : width;
    glViewport(0, 0, sceneWidth, height);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_LIGHTING);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluPerspective(45, static_cast<double>(sceneWidth) / height, 0.2, 90);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    Point p = survey.boat;
    if (chase) {
        gluLookAt(p.x - 5.5f * std::sin(survey.heading), 4.4,
                  p.z + 5.5f * std::cos(survey.heading), p.x, 0.1, p.z, 0, 1, 0);
    } else {
        gluLookAt(13, 18, 20, 0, 0, 0, 0, 1, 0);
    }
    const GLfloat light[] = {-5, 12, 8, 0};
    glLightfv(GL_LIGHT0, GL_POSITION, light);
    tank();
    water();
    markers();
    boat();
    hud();
    auto error = smoke ? glGetError() : GL_NO_ERROR;
    glutSwapBuffers();
    if (smoke && (error != GL_NO_ERROR || ++smokeFrames == 20)) {
        std::exit(error == GL_NO_ERROR ? EXIT_SUCCESS : EXIT_FAILURE);
    }
}

void resize(int w, int h) {
    width = std::max(1, w);
    height = std::max(1, h);
}

float throttle() { return (keys['w'] || up) - (keys['s'] || down); }
float steering() { return (keys['d'] || right) - (keys['a'] || left); }

void keyDown(unsigned char key, int, int) {
    if (key >= 'A' && key <= 'Z') key += 'a' - 'A';
    keys[key] = true;
    if (key >= '1' && key <= '9' && survey.remaining <= 0) {
        survey.selected = key - '1';
        survey.status = "Target " + label(survey.selected) + " selected.";
    }
    switch (key) {
        case 27: std::exit(EXIT_SUCCESS);
        case ' ': survey.begin(throttle() != 0 || steering() != 0); break;
        case 'x': survey.cancel(); break;
        case 'm': survey.metric = (survey.metric + 1) % 3; break;
        case 'c': chase = !chase; break;
        case 'h': controls = !controls; break;
        case 'e': {
            if (survey.samples.empty()) {
                survey.status = "Collect a sample before exporting.";
                break;
            }
            std::ofstream output("AquaMapper_samples.csv");
            survey.csv(output);
            output.close();
            survey.status = output ? "Exported AquaMapper_samples.csv."
                                   : "Could not write AquaMapper_samples.csv.";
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

void arrowDown(int key, int, int) { setArrow(key, true); }
void arrowUp(int key, int, int) { setArrow(key, false); }

void timer(int) {
    auto now = std::chrono::steady_clock::now();
    float dt = std::min(0.05f, std::chrono::duration<float>(now - lastFrame).count());
    lastFrame = now;
    phase += dt;
    survey.move(throttle(), steering(), dt);
    survey.tick(dt);
    glutPostRedisplay();
    glutTimerFunc(16, timer, 0);
}

void entry(int state) {
    if (state == GLUT_LEFT) {
        std::fill(std::begin(keys), std::end(keys), false);
        left = right = up = down = false;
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
    if (smoke) argc = 1;
    if (argc != 1) {
        std::cerr << "Usage: aquamapper [--self-test | --smoke-test]\n";
        return EXIT_FAILURE;
    }
    glutInit(&argc, argv);
    glutInitDisplayMode(GLUT_RGB | GLUT_DOUBLE | GLUT_DEPTH);
    glutInitWindowSize(width, height);
    glutCreateWindow("AquaMapper 3D | Training Tank");
    glClearColor(0.10f, 0.17f, 0.21f, 1);
    glEnable(GL_LIGHT0);
    glEnable(GL_COLOR_MATERIAL);
    glEnable(GL_NORMALIZE);
    const GLfloat ambient[] = {0.36f, 0.36f, 0.36f, 1};
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, ambient);
    glutIgnoreKeyRepeat(1);
    glutDisplayFunc(display);
    glutReshapeFunc(resize);
    glutKeyboardFunc(keyDown);
    glutKeyboardUpFunc(keyUp);
    glutSpecialFunc(arrowDown);
    glutSpecialUpFunc(arrowUp);
    glutEntryFunc(entry);
    lastFrame = std::chrono::steady_clock::now();
    glutTimerFunc(16, timer, 0);
    glutMainLoop();
    return EXIT_SUCCESS;
#endif
}

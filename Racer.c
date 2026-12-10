#define _POSIX_C_SOURCE 200809L

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/select.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define ROAD_W 29
#define ROAD_H 24
#define LANES 4
#define LANE_W 6
#define CAR_W 3
#define CAR_H 3
#define MAX_TRAFFIC 14
#define TARGET_FPS 35

typedef struct {
    int active;
    int lane;
    double y;
    double rel_speed;
    int is_fuel;
    int color;
} RoadEntity;

static struct termios g_orig_termios;
static int g_termios_saved = 0;
static volatile sig_atomic_t g_quit_signal = 0;

static void handle_signal(int sig) {
    (void)sig;
    g_quit_signal = 1;
}

static void restore_terminal(void) {
    if (g_termios_saved) {
        tcsetattr(STDIN_FILENO, TCSANOW, &g_orig_termios);
        g_termios_saved = 0;
    }
    printf("\033[?25h\033[0m\n");
    fflush(stdout);
}

static void init_terminal(void) {
    if (tcgetattr(STDIN_FILENO, &g_orig_termios) == 0) {
        g_termios_saved = 1;
        atexit(restore_terminal);
    }
    struct termios raw = g_orig_termios;
    raw.c_lflag &= (tcflag_t)~(ICANON | ECHO);
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);

    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);

    printf("\033[?25l\033[2J\033[H");
    fflush(stdout);
}

static double now_seconds(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void sleep_seconds(double sec) {
    if (sec <= 0.0) return;
    struct timespec req;
    req.tv_sec = (time_t)sec;
    req.tv_nsec = (long)((sec - (double)req.tv_sec) * 1e9);
    nanosleep(&req, NULL);
}

enum {
    KEY_NONE = 0,
    KEY_LEFT = 1000,
    KEY_RIGHT,
    KEY_UP,
    KEY_DOWN
};

static int read_key(void) {
    fd_set rfds;
    struct timeval rtv = {0, 0};
    FD_ZERO(&rfds);
    FD_SET(STDIN_FILENO, &rfds);
    if (select(STDIN_FILENO + 1, &rfds, NULL, NULL, &rtv) <= 0) return KEY_NONE;

    unsigned char ch;
    if (read(STDIN_FILENO, &ch, 1) != 1) return KEY_NONE;
    if (ch == '\033') {
        unsigned char seq[2];
        fd_set fds;
        struct timeval tv = {0, 2000};
        FD_ZERO(&fds);
        FD_SET(STDIN_FILENO, &fds);
        if (select(STDIN_FILENO + 1, &fds, NULL, NULL, &tv) > 0) {
            if (read(STDIN_FILENO, &seq[0], 1) == 1 && seq[0] == '[') {
                if (read(STDIN_FILENO, &seq[1], 1) == 1) {
                    if (seq[1] == 'A') return KEY_UP;
                    if (seq[1] == 'B') return KEY_DOWN;
                    if (seq[1] == 'C') return KEY_RIGHT;
                    if (seq[1] == 'D') return KEY_LEFT;
                }
            }
        }
        return '\033';
    }
    return (int)ch;
}

static int lane_x(int lane) {
    return 3 + lane * (LANE_W + 1);
}

static void draw_car(char grid[ROAD_H][ROAD_W], unsigned char col[ROAD_H][ROAD_W],
                     int x, int y, unsigned char c, int is_player) {
    const char *art[3];
    if (is_player) {
        art[0] = "/^\\";
        art[1] = "|#|";
        art[2] = "O-O";
    } else {
        art[0] = "o-o";
        art[1] = "[#]";
        art[2] = "\\_/";
    }
    for (int dy = 0; dy < CAR_H; dy++) {
        for (int dx = 0; dx < CAR_W; dx++) {
            int gy = y + dy;
            int gx = x + dx;
            if (gx >= 0 && gx < ROAD_W && gy >= 0 && gy < ROAD_H) {
                grid[gy][gx] = art[dy][dx];
                col[gy][gx] = c;
            }
        }
    }
}

static void spawn_entity(RoadEntity ents[], int is_fuel) {
    for (int i = 0; i < MAX_TRAFFIC; i++) {
        if (!ents[i].active) {
            int lane = rand() % LANES;
            // Avoid spawning directly on top of another car near top
            for (int j = 0; j < MAX_TRAFFIC; j++) {
                if (ents[j].active && ents[j].lane == lane && ents[j].y < 5.0) {
                    lane = (lane + 1) % LANES;
                    break;
                }
            }
            ents[i].active = 1;
            ents[i].lane = lane;
            ents[i].y = -2.0;
            ents[i].is_fuel = is_fuel;
            ents[i].rel_speed = is_fuel ? 0.0 : (double)(rand() % 6);
            ents[i].color = is_fuel ? 4 : (1 + rand() % 2);
            return;
        }
    }
}

static void render(const RoadEntity ents[], int player_lane, int player_y,
                   double scroll, double speed, int score, int best_score,
                   double fuel, int paused, int crashed) {
    char grid[ROAD_H][ROAD_W];
    unsigned char col[ROAD_H][ROAD_W];

    for (int y = 0; y < ROAD_H; y++) {
        for (int x = 0; x < ROAD_W; x++) {
            grid[y][x] = ' ';
            col[y][x] = 0;
        }
        // Road shoulders
        int stripe = ((y + (int)scroll) % 2 == 0);
        grid[y][0] = stripe ? '#' : '|';
        grid[y][ROAD_W - 1] = stripe ? '#' : '|';
        col[y][0] = stripe ? 1 : 5;
        col[y][ROAD_W - 1] = stripe ? 1 : 5;

        // Lane dividers
        for (int l = 1; l < LANES; l++) {
            int lx = 1 + l * (LANE_W + 1);
            if (((y + (int)scroll) % 4) < 2) {
                grid[y][lx] = '|';
                col[y][lx] = 5;
            }
        }
    }

    for (int i = 0; i < MAX_TRAFFIC; i++) {
        if (!ents[i].active) continue;
        int ex = lane_x(ents[i].lane);
        int ey = (int)(ents[i].y + 0.5);
        if (ents[i].is_fuel) {
            if (ey >= 0 && ey < ROAD_H) {
                grid[ey][ex + 1] = '$';
                col[ey][ex + 1] = 4;
            }
        } else {
            draw_car(grid, col, ex, ey, (unsigned char)ents[i].color, 0);
        }
    }

    draw_car(grid, col, lane_x(player_lane), player_y, crashed ? 1 : 3, 1);

    char buf[16384];
    int p = 0;
    p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                  "\033[H\033[1;36m=== HIGHWAY RACER ===\033[0m\033[K\n");

    for (int y = 0; y < ROAD_H; y++) {
        for (int x = 0; x < ROAD_W; x++) {
            unsigned char c = col[y][x];
            if (c == 1) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[1;31m%c\033[0m", grid[y][x]);
            else if (c == 2) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[1;33m%c\033[0m", grid[y][x]);
            else if (c == 3) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[1;36m%c\033[0m", grid[y][x]);
            else if (c == 4) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[1;32m%c\033[0m", grid[y][x]);
            else if (c == 5) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[0;37m%c\033[0m", grid[y][x]);
            else buf[p++] = grid[y][x];
        }
        if (y == 2) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "  Score : \033[1;32m%d\033[0m", score);
        else if (y == 4) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "  Best  : %d", best_score);
        else if (y == 6) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "  Speed : \033[1;33m%.0f km/h\033[0m", speed * 5.0);
        else if (y == 8) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "  Fuel  : %s%.0f%%\033[0m",
                                      fuel < 25.0 ? "\033[1;31m" : "\033[1;32m", fuel);
        p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[K\n");
    }

    if (crashed) {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "\033[1;31m%s\033[0m Press [r] to restart or [q] to quit.\033[K\n",
                      fuel <= 0.0 ? "OUT OF FUEL!" : "CRASHED!");
    } else if (paused) {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "\033[1;33mPAUSED\033[0m - Press [p] to resume or [q] to quit.\033[K\n");
    } else {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "Controls: [a/d] Steer  [w/s] Gas/Brake  [p] Pause  [q] Quit\033[K\n");
    }
    write(STDOUT_FILENO, buf, (size_t)p);
}

int main(void) {
    srand((unsigned int)time(NULL));
    init_terminal();

    int best_score = 0;
    const double frame_dt = 1.0 / TARGET_FPS;

    while (!g_quit_signal) {
        RoadEntity ents[MAX_TRAFFIC] = {0};
        int player_lane = 1;
        int player_y = ROAD_H - 4;
        double speed = 16.0;
        double scroll = 0.0;
        double fuel = 100.0;
        double spawn_timer = 0.0;
        double fuel_timer = 0.0;
        double score_acc = 0.0;
        int score = 0;
        int paused = 0;
        int crashed = 0;
        double last_t = now_seconds();

        while (!g_quit_signal) {
            double t = now_seconds();
            double dt = t - last_t;
            last_t = t;
            if (dt > 0.1) dt = 0.1;

            int key;
            int restart = 0;
            while ((key = read_key()) != KEY_NONE) {
                if (key == 'q' || key == 'Q') return 0;
                if (crashed) {
                    if (key == 'r' || key == 'R') {
                        restart = 1;
                        break;
                    }
                    continue;
                }
                if (key == 'p' || key == 'P') {
                    paused = !paused;
                    continue;
                }
                if (paused) continue;

                if ((key == 'a' || key == 'A' || key == KEY_LEFT) && player_lane > 0) {
                    player_lane--;
                } else if ((key == 'd' || key == 'D' || key == KEY_RIGHT) && player_lane < LANES - 1) {
                    player_lane++;
                } else if (key == 'w' || key == 'W' || key == KEY_UP) {
                    speed += 3.0;
                    if (speed > 38.0) speed = 38.0;
                } else if (key == 's' || key == 'S' || key == KEY_DOWN) {
                    speed -= 3.0;
                    if (speed < 10.0) speed = 10.0;
                }
            }
            if (restart) break;

            if (!paused && !crashed) {
                scroll += speed * dt;
                score_acc += speed * dt;
                score = (int)score_acc;
                if (score > best_score) best_score = score;

                fuel -= (1.5 + speed * 0.06) * dt;
                if (fuel <= 0.0) {
                    fuel = 0.0;
                    crashed = 1;
                }

                spawn_timer += dt;
                double spawn_interval = 0.95 - speed * 0.015;
                if (spawn_interval < 0.35) spawn_interval = 0.35;
                if (spawn_timer >= spawn_interval) {
                    spawn_timer = 0.0;
                    spawn_entity(ents, 0);
                }

                fuel_timer += dt;
                if (fuel_timer >= 4.5) {
                    fuel_timer = 0.0;
                    spawn_entity(ents, 1);
                }

                for (int i = 0; i < MAX_TRAFFIC; i++) {
                    if (!ents[i].active) continue;
                    ents[i].y += (speed - ents[i].rel_speed) * dt;
                    if (ents[i].y >= ROAD_H + 2) {
                        ents[i].active = 0;
                        continue;
                    }
                    if (ents[i].lane == player_lane) {
                        int ey = (int)(ents[i].y + 0.5);
                        if (ents[i].is_fuel) {
                            if (ey >= player_y && ey < player_y + CAR_H) {
                                ents[i].active = 0;
                                fuel += 28.0;
                                if (fuel > 100.0) fuel = 100.0;
                                score_acc += 25.0;
                            }
                        } else {
                            if (ey + CAR_H - 1 >= player_y && ey <= player_y + CAR_H - 1) {
                                crashed = 1;
                            }
                        }
                    }
                }
            }

            render(ents, player_lane, player_y, scroll, speed, score, best_score, fuel, paused, crashed);
            double elapsed = now_seconds() - t;
            sleep_seconds(frame_dt - elapsed);
        }
    }

    return 0;
}

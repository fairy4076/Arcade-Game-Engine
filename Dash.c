#define _POSIX_C_SOURCE 200809L

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/select.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define VIEW_W 68
#define VIEW_H 20
#define GROUND_Y (VIEW_H - 2)
#define PLAYER_X 10
#define TARGET_FPS 35
#define MAX_OBS 24

typedef enum {
    OBS_SPIKE = 0,
    OBS_DOUBLE_SPIKE,
    OBS_TALL_BLOCK,
    OBS_PLATFORM
} ObsType;

typedef struct {
    int active;
    ObsType type;
    double x;
    int y;
    int w;
    int h;
} Obstacle;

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
    KEY_UP = 1000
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
                if (read(STDIN_FILENO, &seq[1], 1) == 1 && seq[1] == 'A') {
                    return KEY_UP;
                }
            }
        }
        return '\033';
    }
    return (int)ch;
}

static void spawn_obstacle(Obstacle obs[], double x_pos) {
    for (int i = 0; i < MAX_OBS; i++) {
        if (!obs[i].active) {
            int r = rand() % 100;
            obs[i].active = 1;
            obs[i].x = x_pos;
            if (r < 35) {
                obs[i].type = OBS_SPIKE;
                obs[i].w = 2;
                obs[i].h = 1;
                obs[i].y = GROUND_Y - 1;
            } else if (r < 60) {
                obs[i].type = OBS_DOUBLE_SPIKE;
                obs[i].w = 4;
                obs[i].h = 1;
                obs[i].y = GROUND_Y - 1;
            } else if (r < 80) {
                obs[i].type = OBS_TALL_BLOCK;
                obs[i].w = 2;
                obs[i].h = 2;
                obs[i].y = GROUND_Y - 2;
            } else {
                obs[i].type = OBS_PLATFORM;
                obs[i].w = 7;
                obs[i].h = 1;
                obs[i].y = GROUND_Y - 3;
            }
            return;
        }
    }
}

static void render(const Obstacle obs[], double player_y, int on_ground,
                   int distance, int best_dist, int attempts, int paused, int dead) {
    char screen[VIEW_H][VIEW_W];
    unsigned char col[VIEW_H][VIEW_W];

    for (int y = 0; y < VIEW_H; y++) {
        for (int x = 0; x < VIEW_W; x++) {
            screen[y][x] = ' ';
            col[y][x] = 0;
        }
    }

    // Parallax background stars
    for (int x = 0; x < VIEW_W; x++) {
        int sx = (x + distance / 3) % 17;
        if (sx == 0) {
            screen[2 + (x % 5)][x] = '.';
            col[2 + (x % 5)][x] = 4;
        }
    }

    // Ground
    for (int x = 0; x < VIEW_W; x++) {
        screen[GROUND_Y][x] = ((x + distance) % 4 == 0) ? '=' : '-';
        col[GROUND_Y][x] = 3;
        screen[GROUND_Y + 1][x] = '#';
        col[GROUND_Y + 1][x] = 4;
    }

    // Obstacles
    for (int i = 0; i < MAX_OBS; i++) {
        if (!obs[i].active) continue;
        int ox = (int)(obs[i].x + 0.5);
        for (int dy = 0; dy < obs[i].h; dy++) {
            for (int dx = 0; dx < obs[i].w; dx++) {
                int gx = ox + dx;
                int gy = obs[i].y + dy;
                if (gx < 0 || gx >= VIEW_W || gy < 0 || gy >= VIEW_H) continue;
                if (obs[i].type == OBS_SPIKE || obs[i].type == OBS_DOUBLE_SPIKE) {
                    screen[gy][gx] = (dx % 2 == 0) ? '/' : '\\';
                    col[gy][gx] = 1;
                } else if (obs[i].type == OBS_TALL_BLOCK) {
                    screen[gy][gx] = '#';
                    col[gy][gx] = 2;
                } else {
                    screen[gy][gx] = '=';
                    col[gy][gx] = 3;
                }
            }
        }
    }

    // Player cube (2x1)
    int py = (int)(player_y + 0.5);
    if (py >= 0 && py < VIEW_H) {
        screen[py][PLAYER_X] = dead ? 'X' : '[';
        screen[py][PLAYER_X + 1] = dead ? 'X' : ']';
        col[py][PLAYER_X] = dead ? 1 : (on_ground ? 5 : 6);
        col[py][PLAYER_X + 1] = col[py][PLAYER_X];
    }

    char buf[16384];
    int p = 0;
    p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                  "\033[H\033[1;35m=== TERMINAL DASH ===\033[0m  Attempt #%d   Dist: \033[1;32m%dm\033[0m   Best: %dm\033[K\n",
                  attempts, distance, best_dist);

    for (int y = 0; y < VIEW_H; y++) {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p, "|");
        for (int x = 0; x < VIEW_W; x++) {
            unsigned char c = col[y][x];
            if (c == 1) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[1;31m%c\033[0m", screen[y][x]);
            else if (c == 2) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[1;33m%c\033[0m", screen[y][x]);
            else if (c == 3) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[1;36m%c\033[0m", screen[y][x]);
            else if (c == 4) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[0;34m%c\033[0m", screen[y][x]);
            else if (c == 5) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[1;32m%c\033[0m", screen[y][x]);
            else if (c == 6) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[1;37m%c\033[0m", screen[y][x]);
            else buf[p++] = screen[y][x];
        }
        p += snprintf(buf + p, sizeof(buf) - (size_t)p, "|\033[K\n");
    }

    if (dead) {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "\033[1;31mCRASHED!\033[0m Press [Space/r] to retry or [q] to quit.\033[K\n");
    } else if (paused) {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "\033[1;33mPAUSED\033[0m - Press [p] to resume or [q] to quit.\033[K\n");
    } else {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "Controls: [Space / w / Up] Jump   [p] Pause   [r] Restart   [q] Quit\033[K\n");
    }
    write(STDOUT_FILENO, buf, (size_t)p);
}

int main(void) {
    srand((unsigned int)time(NULL));
    init_terminal();

    int best_dist = 0;
    int attempts = 0;
    const double frame_dt = 1.0 / TARGET_FPS;

    while (!g_quit_signal) {
        attempts++;
        Obstacle obs[MAX_OBS] = {0};
        double player_y = (double)(GROUND_Y - 1);
        double vy = 0.0;
        int on_ground = 1;
        double dist_f = 0.0;
        double next_spawn = 28.0;
        int paused = 0;
        int dead = 0;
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
                if (key == 'r' || key == 'R') {
                    restart = 1;
                    break;
                }
                if (dead) {
                    if (key == ' ' || key == 'w' || key == 'W' || key == KEY_UP) {
                        restart = 1;
                        break;
                    }
                    continue;
                }
                if (key == 'p' || key == 'P') {
                    paused = !paused;
                    continue;
                }
                if (!paused && (key == ' ' || key == 'w' || key == 'W' || key == KEY_UP)) {
                    if (on_ground) {
                        vy = -17.5;
                        on_ground = 0;
                    }
                }
            }
            if (restart) break;

            if (!paused && !dead) {
                double speed = 26.0 + dist_f * 0.035;
                if (speed > 44.0) speed = 44.0;

                double prev_y = player_y;
                vy += 48.0 * dt;
                player_y += vy * dt;
                on_ground = 0;

                if (player_y >= (double)(GROUND_Y - 1)) {
                    player_y = (double)(GROUND_Y - 1);
                    vy = 0.0;
                    on_ground = 1;
                }

                dist_f += speed * dt;
                if ((int)dist_f > best_dist) best_dist = (int)dist_f;

                next_spawn -= speed * dt;
                if (next_spawn <= 0.0) {
                    spawn_obstacle(obs, (double)VIEW_W + 2.0);
                    next_spawn = 18.0 + (double)(rand() % 18);
                }

                int py = (int)(player_y + 0.5);
                int prev_py = (int)(prev_y + 0.5);

                for (int i = 0; i < MAX_OBS; i++) {
                    if (!obs[i].active) continue;
                    obs[i].x -= speed * dt;
                    if (obs[i].x + obs[i].w < 0) {
                        obs[i].active = 0;
                        continue;
                    }

                    int ox0 = (int)(obs[i].x + 0.5);
                    int ox1 = ox0 + obs[i].w - 1;
                    int oy0 = obs[i].y;
                    int oy1 = oy0 + obs[i].h - 1;

                    // Overlap with player [PLAYER_X, PLAYER_X + 1]
                    if (ox1 >= PLAYER_X && ox0 <= PLAYER_X + 1) {
                        if (obs[i].type == OBS_PLATFORM) {
                            // Land on top if falling onto platform
                            if (vy >= 0.0 && prev_py <= oy0 - 1 && py >= oy0 - 1) {
                                player_y = (double)(oy0 - 1);
                                vy = 0.0;
                                on_ground = 1;
                                py = oy0 - 1;
                            } else if (py >= oy0 && py <= oy1) {
                                dead = 1;
                            }
                        } else {
                            if (py >= oy0 && py <= oy1) {
                                dead = 1;
                            }
                        }
                    }
                }
            }

            render(obs, player_y, on_ground, (int)dist_f, best_dist, attempts, paused, dead);
            double elapsed = now_seconds() - t;
            sleep_seconds(frame_dt - elapsed);
        }
    }

    return 0;
}

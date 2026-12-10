#define _POSIX_C_SOURCE 200809L

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define BOARD_W 34
#define BOARD_H 24
#define MAX_ASTEROIDS 24
#define MAX_BULLETS 32
#define TARGET_FPS 30

typedef struct {
    int active;
    int x;
    double y;
    double speed;
    int hp;
    int max_hp;
} Asteroid;

typedef struct {
    int active;
    int x;
    double y;
} Bullet;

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

static void spawn_asteroid(Asteroid asteroids[], int score) {
    for (int i = 0; i < MAX_ASTEROIDS; i++) {
        if (!asteroids[i].active) {
            int max_hp = 3 + score / 15;
            if (max_hp > 9) max_hp = 9;
            int hp = 1 + rand() % max_hp;
            asteroids[i].active = 1;
            asteroids[i].x = 2 + rand() % (BOARD_W - 4);
            asteroids[i].y = 1.0;
            asteroids[i].hp = hp;
            asteroids[i].max_hp = hp;
            asteroids[i].speed = 3.2 + ((double)(rand() % 25) / 10.0) + (double)score * 0.04;
            if (asteroids[i].speed > 11.0) asteroids[i].speed = 11.0;
            return;
        }
    }
}

static void fire_bullet(Bullet bullets[], int ship_x, int ship_y) {
    for (int i = 0; i < MAX_BULLETS; i++) {
        if (!bullets[i].active) {
            bullets[i].active = 1;
            bullets[i].x = ship_x;
            bullets[i].y = (double)(ship_y - 1);
            return;
        }
    }
}

static void render_frame(const Asteroid asteroids[], const Bullet bullets[],
                         int ship_x, int ship_y, int health, int score,
                         int high_score, int paused, int game_over) {
    char grid[BOARD_H][BOARD_W];
    unsigned char color[BOARD_H][BOARD_W];

    for (int y = 0; y < BOARD_H; y++) {
        for (int x = 0; x < BOARD_W; x++) {
            grid[y][x] = ' ';
            color[y][x] = 0;
        }
    }

    for (int i = 0; i < MAX_BULLETS; i++) {
        if (!bullets[i].active) continue;
        int bx = bullets[i].x;
        int by = (int)(bullets[i].y + 0.5);
        if (bx >= 0 && bx < BOARD_W && by >= 0 && by < BOARD_H) {
            grid[by][bx] = '|';
            color[by][bx] = 3; // cyan
        }
    }

    for (int i = 0; i < MAX_ASTEROIDS; i++) {
        if (!asteroids[i].active) continue;
        int ax = asteroids[i].x;
        int ay = (int)(asteroids[i].y + 0.5);
        if (ay < 0 || ay >= BOARD_H) continue;
        char left = '(', right = ')';
        unsigned char c = 2; // yellow
        if (asteroids[i].hp >= 7) {
            left = '{';
            right = '}';
            c = 1; // red
        } else if (asteroids[i].hp <= 2) {
            c = 4; // green
        }
        if (ax - 1 >= 0 && ax - 1 < BOARD_W) {
            grid[ay][ax - 1] = left;
            color[ay][ax - 1] = c;
        }
        if (ax >= 0 && ax < BOARD_W) {
            grid[ay][ax] = (char)('0' + asteroids[i].hp);
            color[ay][ax] = c;
        }
        if (ax + 1 >= 0 && ax + 1 < BOARD_W) {
            grid[ay][ax + 1] = right;
            color[ay][ax + 1] = c;
        }
    }

    if (!game_over) {
        if (ship_x >= 0 && ship_x < BOARD_W && ship_y >= 0 && ship_y < BOARD_H) {
            grid[ship_y][ship_x] = '^';
            color[ship_y][ship_x] = 5; // bright white/blue
        }
        if (ship_x - 1 >= 0) {
            grid[ship_y][ship_x - 1] = '/';
            color[ship_y][ship_x - 1] = 3;
        }
        if (ship_x + 1 < BOARD_W) {
            grid[ship_y][ship_x + 1] = '\\';
            color[ship_y][ship_x + 1] = 3;
        }
    }

    char out[16384];
    int pos = 0;
    pos += snprintf(out + pos, sizeof(out) - (size_t)pos, "\033[H\033[1;36m=== ASTEROID SHOOTER ===\033[0m\033[K\n");
    pos += snprintf(out + pos, sizeof(out) - (size_t)pos, "+");
    for (int x = 0; x < BOARD_W; x++) pos += snprintf(out + pos, sizeof(out) - (size_t)pos, "-");
    pos += snprintf(out + pos, sizeof(out) - (size_t)pos, "+\033[K\n");

    for (int y = 0; y < BOARD_H; y++) {
        pos += snprintf(out + pos, sizeof(out) - (size_t)pos, "|");
        for (int x = 0; x < BOARD_W; x++) {
            unsigned char c = color[y][x];
            if (c == 1) pos += snprintf(out + pos, sizeof(out) - (size_t)pos, "\033[1;31m%c\033[0m", grid[y][x]);
            else if (c == 2) pos += snprintf(out + pos, sizeof(out) - (size_t)pos, "\033[1;33m%c\033[0m", grid[y][x]);
            else if (c == 3) pos += snprintf(out + pos, sizeof(out) - (size_t)pos, "\033[1;36m%c\033[0m", grid[y][x]);
            else if (c == 4) pos += snprintf(out + pos, sizeof(out) - (size_t)pos, "\033[1;32m%c\033[0m", grid[y][x]);
            else if (c == 5) pos += snprintf(out + pos, sizeof(out) - (size_t)pos, "\033[1;37m%c\033[0m", grid[y][x]);
            else out[pos++] = grid[y][x];
        }
        pos += snprintf(out + pos, sizeof(out) - (size_t)pos, "|\033[K\n");
    }

    pos += snprintf(out + pos, sizeof(out) - (size_t)pos, "+");
    for (int x = 0; x < BOARD_W; x++) pos += snprintf(out + pos, sizeof(out) - (size_t)pos, "-");
    pos += snprintf(out + pos, sizeof(out) - (size_t)pos, "+\033[K\n");

    pos += snprintf(out + pos, sizeof(out) - (size_t)pos,
                    "Health: \033[1;31m%d\033[0m   Score: \033[1;32m%d\033[0m   Best: %d\033[K\n",
                    health, score, high_score);
    if (game_over) {
        pos += snprintf(out + pos, sizeof(out) - (size_t)pos,
                        "\033[1;31mGAME OVER!\033[0m Press 'r' to restart or 'q' to quit.\033[K\n");
    } else if (paused) {
        pos += snprintf(out + pos, sizeof(out) - (size_t)pos,
                        "\033[1;33mPAUSED\033[0m - Press 'p' to resume or 'q' to quit.\033[K\n");
    } else {
        pos += snprintf(out + pos, sizeof(out) - (size_t)pos,
                        "Controls: [a/d or Arrows] Move  [w/Space] Shoot  [p] Pause  [q] Quit\033[K\n");
    }

    write(STDOUT_FILENO, out, (size_t)pos);
}

int main(void) {
    srand((unsigned int)time(NULL));
    init_terminal();

    int high_score = 0;
    const double frame_dt = 1.0 / TARGET_FPS;

    while (!g_quit_signal) {
        Asteroid asteroids[MAX_ASTEROIDS] = {0};
        Bullet bullets[MAX_BULLETS] = {0};
        int ship_x = BOARD_W / 2;
        int ship_y = BOARD_H - 2;
        int health = 3;
        int score = 0;
        int paused = 0;
        int game_over = 0;
        double spawn_timer = 0.0;
        double fire_cooldown = 0.0;
        double last_t = now_seconds();

        while (!g_quit_signal) {
            double t = now_seconds();
            double dt = t - last_t;
            last_t = t;
            if (dt > 0.1) dt = 0.1;

            int key;
            int restart = 0;
            while ((key = read_key()) != KEY_NONE) {
                if (key == 'q' || key == 'Q') {
                    return 0;
                }
                if (game_over) {
                    if (key == 'r' || key == 'R') {
                        restart = 1;
                    }
                    continue;
                }
                if (key == 'p' || key == 'P') {
                    paused = !paused;
                    continue;
                }
                if (paused) continue;

                if (key == 'a' || key == 'A' || key == KEY_LEFT) {
                    if (ship_x > 1) ship_x--;
                } else if (key == 'd' || key == 'D' || key == KEY_RIGHT) {
                    if (ship_x < BOARD_W - 2) ship_x++;
                } else if (key == 'w' || key == 'W' || key == ' ' || key == KEY_UP) {
                    if (fire_cooldown <= 0.0) {
                        fire_bullet(bullets, ship_x, ship_y);
                        fire_cooldown = 0.12;
                    }
                }
            }
            if (restart) break;

            if (!paused && !game_over) {
                if (fire_cooldown > 0.0) fire_cooldown -= dt;

                spawn_timer += dt;
                double spawn_interval = 1.15 - (double)score * 0.008;
                if (spawn_interval < 0.35) spawn_interval = 0.35;
                if (spawn_timer >= spawn_interval) {
                    spawn_timer = 0.0;
                    spawn_asteroid(asteroids, score);
                }

                // Update bullets
                for (int i = 0; i < MAX_BULLETS; i++) {
                    if (!bullets[i].active) continue;
                    bullets[i].y -= 26.0 * dt;
                    if (bullets[i].y < 0.0) {
                        bullets[i].active = 0;
                    }
                }

                // Update asteroids & collisions
                for (int i = 0; i < MAX_ASTEROIDS; i++) {
                    if (!asteroids[i].active) continue;
                    asteroids[i].y += asteroids[i].speed * dt;
                    int ax = asteroids[i].x;
                    int ay = (int)(asteroids[i].y + 0.5);

                    // Bullet collision
                    for (int b = 0; b < MAX_BULLETS; b++) {
                        if (!bullets[b].active) continue;
                        int bx = bullets[b].x;
                        int by = (int)(bullets[b].y + 0.5);
                        if (abs(bx - ax) <= 1 && abs(by - ay) <= 1) {
                            bullets[b].active = 0;
                            asteroids[i].hp--;
                            if (asteroids[i].hp <= 0) {
                                asteroids[i].active = 0;
                                score += asteroids[i].max_hp;
                                if (score > high_score) high_score = score;
                                break;
                            }
                        }
                    }
                    if (!asteroids[i].active) continue;

                    // Ship collision
                    if (abs(ay - ship_y) <= 0 && abs(ax - ship_x) <= 2) {
                        asteroids[i].active = 0;
                        health--;
                    } else if (ay >= BOARD_H) {
                        asteroids[i].active = 0;
                        health--;
                    }

                    if (health <= 0) {
                        health = 0;
                        game_over = 1;
                    }
                }
            }

            render_frame(asteroids, bullets, ship_x, ship_y, health, score, high_score, paused, game_over);

            double elapsed = now_seconds() - t;
            sleep_seconds(frame_dt - elapsed);
        }
    }

    return 0;
}

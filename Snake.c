#define _POSIX_C_SOURCE 200809L

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/select.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define BOARD_W 30
#define BOARD_H 20
#define MAX_SNAKE (BOARD_W * BOARD_H)
#define TARGET_FPS 30

typedef struct {
    int x;
    int y;
} Point;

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

static int occupies_snake(const Point snake[], int len, int x, int y) {
    for (int i = 0; i < len; i++) {
        if (snake[i].x == x && snake[i].y == y) return 1;
    }
    return 0;
}

static Point spawn_food(const Point snake[], int len, Point avoid) {
    Point pt = {0, 0};
    for (int attempt = 0; attempt < 500; attempt++) {
        int x = rand() % BOARD_W;
        int y = rand() % BOARD_H;
        if (!occupies_snake(snake, len, x, y) && !(x == avoid.x && y == avoid.y)) {
            pt.x = x;
            pt.y = y;
            return pt;
        }
    }
    for (int y = 0; y < BOARD_H; y++) {
        for (int x = 0; x < BOARD_W; x++) {
            if (!occupies_snake(snake, len, x, y)) {
                pt.x = x;
                pt.y = y;
                return pt;
            }
        }
    }
    return pt;
}

static void render(const Point snake[], int len, Point food, Point bonus,
                   int bonus_active, double bonus_timer, int score,
                   int best_score, int wrap_walls, int paused, int game_over) {
    char grid[BOARD_H][BOARD_W];
    unsigned char col[BOARD_H][BOARD_W];

    for (int y = 0; y < BOARD_H; y++) {
        for (int x = 0; x < BOARD_W; x++) {
            grid[y][x] = ' ';
            col[y][x] = 0;
        }
    }

    grid[food.y][food.x] = '*';
    col[food.y][food.x] = 1;

    if (bonus_active) {
        grid[bonus.y][bonus.x] = '$';
        col[bonus.y][bonus.x] = 2;
    }

    for (int i = len - 1; i >= 1; i--) {
        grid[snake[i].y][snake[i].x] = 'o';
        col[snake[i].y][snake[i].x] = 3;
    }
    grid[snake[0].y][snake[0].x] = game_over ? 'X' : '@';
    col[snake[0].y][snake[0].x] = game_over ? 1 : 4;

    char buf[16384];
    int p = 0;
    p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                  "\033[H\033[1;32m=== SNAKE ===\033[0m   Score: \033[1;32m%d\033[0m   Best: %d   Walls: %s\033[K\n",
                  score, best_score, wrap_walls ? "Wrap" : "Solid");

    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "+");
    for (int x = 0; x < BOARD_W * 2; x++) buf[p++] = '-';
    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "+\033[K\n");

    for (int y = 0; y < BOARD_H; y++) {
        buf[p++] = '|';
        for (int x = 0; x < BOARD_W; x++) {
            unsigned char c = col[y][x];
            if (c == 1) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[1;31m%c \033[0m", grid[y][x]);
            else if (c == 2) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[1;33m%c \033[0m", grid[y][x]);
            else if (c == 3) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[0;32m%c \033[0m", grid[y][x]);
            else if (c == 4) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[1;36m%c \033[0m", grid[y][x]);
            else {
                buf[p++] = ' ';
                buf[p++] = ' ';
            }
        }
        p += snprintf(buf + p, sizeof(buf) - (size_t)p, "|\033[K\n");
    }

    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "+");
    for (int x = 0; x < BOARD_W * 2; x++) buf[p++] = '-';
    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "+\033[K\n");

    if (bonus_active) {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "\033[1;33mBONUS '$' ACTIVE (%.1fs left)!\033[0m\033[K\n", bonus_timer);
    } else {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p, "Length: %d\033[K\n", len);
    }

    if (game_over) {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "\033[1;31mGAME OVER!\033[0m Press [r] to restart or [q] to quit.\033[K\n");
    } else if (paused) {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "\033[1;33mPAUSED\033[0m - Press [p] to resume or [q] to quit.\033[K\n");
    } else {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "Controls: [wasd/Arrows] Move  [m] Toggle Walls  [p] Pause  [q] Quit\033[K\n");
    }
    write(STDOUT_FILENO, buf, (size_t)p);
}

int main(void) {
    srand((unsigned int)time(NULL));
    init_terminal();

    int best_score = 0;
    int wrap_walls = 0;
    const double frame_dt = 1.0 / TARGET_FPS;

    while (!g_quit_signal) {
        Point snake[MAX_SNAKE];
        int len = 4;
        for (int i = 0; i < len; i++) {
            snake[i].x = BOARD_W / 2 - i;
            snake[i].y = BOARD_H / 2;
        }
        int dx = 1, dy = 0;
        int next_dx = 1, next_dy = 0;
        Point bonus = {-1, -1};
        Point food = spawn_food(snake, len, bonus);
        int bonus_active = 0;
        double bonus_timer = 0.0;
        int foods_eaten = 0;
        int score = 0;
        int paused = 0;
        int game_over = 0;
        double move_acc = 0.0;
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
                if (key == 'm' || key == 'M') {
                    wrap_walls = !wrap_walls;
                    continue;
                }
                if (game_over) continue;
                if (key == 'p' || key == 'P') {
                    paused = !paused;
                    continue;
                }
                if (paused) continue;

                if ((key == 'w' || key == 'W' || key == KEY_UP) && dy != 1) {
                    next_dx = 0;
                    next_dy = -1;
                } else if ((key == 's' || key == 'S' || key == KEY_DOWN) && dy != -1) {
                    next_dx = 0;
                    next_dy = 1;
                } else if ((key == 'a' || key == 'A' || key == KEY_LEFT) && dx != 1) {
                    next_dx = -1;
                    next_dy = 0;
                } else if ((key == 'd' || key == 'D' || key == KEY_RIGHT) && dx != -1) {
                    next_dx = 1;
                    next_dy = 0;
                }
            }
            if (restart) break;

            if (!paused && !game_over) {
                if (bonus_active) {
                    bonus_timer -= dt;
                    if (bonus_timer <= 0.0) {
                        bonus_active = 0;
                    }
                }

                double step_interval = 0.13 - (double)(len - 4) * 0.002;
                if (step_interval < 0.055) step_interval = 0.055;
                move_acc += dt;

                if (move_acc >= step_interval) {
                    move_acc -= step_interval;
                    dx = next_dx;
                    dy = next_dy;

                    Point head = {snake[0].x + dx, snake[0].y + dy};
                    if (wrap_walls) {
                        if (head.x < 0) head.x = BOARD_W - 1;
                        if (head.x >= BOARD_W) head.x = 0;
                        if (head.y < 0) head.y = BOARD_H - 1;
                        if (head.y >= BOARD_H) head.y = 0;
                    } else {
                        if (head.x < 0 || head.x >= BOARD_W || head.y < 0 || head.y >= BOARD_H) {
                            game_over = 1;
                        }
                    }

                    int ate_food = (head.x == food.x && head.y == food.y);
                    int ate_bonus = (bonus_active && head.x == bonus.x && head.y == bonus.y);

                    if (!game_over) {
                        int check_len = (ate_food || ate_bonus) ? len : len - 1;
                        if (occupies_snake(snake, check_len, head.x, head.y)) {
                            game_over = 1;
                        }
                    }

                    if (!game_over) {
                        int new_len = len + ((ate_food || ate_bonus) && len < MAX_SNAKE ? 1 : 0);
                        for (int i = new_len - 1; i >= 1; i--) {
                            snake[i] = snake[i - 1];
                        }
                        snake[0] = head;
                        len = new_len;

                        if (ate_food) {
                            score += 10;
                            foods_eaten++;
                            food = spawn_food(snake, len, bonus_active ? bonus : (Point){-1, -1});
                            if (!bonus_active && (foods_eaten % 5 == 0)) {
                                bonus = spawn_food(snake, len, food);
                                bonus_active = 1;
                                bonus_timer = 7.0;
                            }
                        }
                        if (ate_bonus) {
                            score += 50;
                            bonus_active = 0;
                        }
                        if (score > best_score) best_score = score;
                    }
                }
            }

            render(snake, len, food, bonus, bonus_active, bonus_timer,
                   score, best_score, wrap_walls, paused, game_over);
            double elapsed = now_seconds() - t;
            sleep_seconds(frame_dt - elapsed);
        }
    }

    return 0;
}

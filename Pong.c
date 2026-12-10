#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/select.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define FIELD_W 64
#define FIELD_H 22
#define PADDLE_H 5
#define WIN_SCORE 7
#define TARGET_FPS 45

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
    KEY_UP = 1000,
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
                }
            }
        }
        return '\033';
    }
    return (int)ch;
}

static void reset_ball(double *bx, double *by, double *vx, double *vy, int dir) {
    *bx = (double)FIELD_W / 2.0;
    *by = (double)FIELD_H / 2.0;
    double angle = ((double)(rand() % 60) - 30.0) * 3.14159265 / 180.0;
    double speed = 34.0;
    *vx = (double)dir * speed * cos(angle);
    *vy = speed * sin(angle);
}

static void render(double p1_y, double p2_y, double bx, double by,
                   int s1, int s2, int ai_mode, int paused, int winner) {
    char buf[16384];
    int p = 0;
    p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                  "\033[H\033[1;36m=== TERMINAL PONG ===\033[0m   Mode: %s   First to %d\033[K\n",
                  ai_mode ? "1P vs AI" : "2P Local", WIN_SCORE);
    p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                  "   Player 1: \033[1;32m%d\033[0m                              %s: \033[1;33m%d\033[0m\033[K\n",
                  s1, ai_mode ? "AI" : "Player 2", s2);

    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "+");
    for (int x = 0; x < FIELD_W; x++) buf[p++] = '-';
    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "+\033[K\n");

    int ip1 = (int)(p1_y + 0.5);
    int ip2 = (int)(p2_y + 0.5);
    int ibx = (int)(bx + 0.5);
    int iby = (int)(by + 0.5);

    for (int y = 0; y < FIELD_H; y++) {
        buf[p++] = '|';
        for (int x = 0; x < FIELD_W; x++) {
            if (x == 2 && y >= ip1 && y < ip1 + PADDLE_H) {
                p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[1;32m#\033[0m");
            } else if (x == FIELD_W - 3 && y >= ip2 && y < ip2 + PADDLE_H) {
                p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[1;33m#\033[0m");
            } else if (x == ibx && y == iby) {
                p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[1;37mO\033[0m");
            } else if (x == FIELD_W / 2 && (y % 2 == 0)) {
                p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[0;34m:\033[0m");
            } else {
                buf[p++] = ' ';
            }
        }
        p += snprintf(buf + p, sizeof(buf) - (size_t)p, "|\033[K\n");
    }

    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "+");
    for (int x = 0; x < FIELD_W; x++) buf[p++] = '-';
    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "+\033[K\n");

    if (winner != 0) {
        const char *name = (winner == 1) ? "Player 1" : (ai_mode ? "AI" : "Player 2");
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "\033[1;32m%s WINS!\033[0m Press [r] to rematch, [m] switch mode, or [q] quit.\033[K\n",
                      name);
    } else if (paused) {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "\033[1;33mPAUSED\033[0m - Press [p] to resume, [m] switch mode, or [q] quit.\033[K\n");
    } else {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "P1: [w/s]  %s  [m] Mode  [p] Pause  [q] Quit\033[K\n",
                      ai_mode ? "(AI Opponent)" : "P2: [Up/Down or i/k]");
    }
    write(STDOUT_FILENO, buf, (size_t)p);
}

int main(void) {
    srand((unsigned int)time(NULL));
    init_terminal();

    int ai_mode = 1;
    const double frame_dt = 1.0 / TARGET_FPS;

    while (!g_quit_signal) {
        double p1_y = (double)(FIELD_H - PADDLE_H) / 2.0;
        double p2_y = p1_y;
        double bx, by, vx, vy;
        reset_ball(&bx, &by, &vx, &vy, (rand() % 2) ? 1 : -1);
        int s1 = 0, s2 = 0;
        int paused = 0;
        int winner = 0;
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
                    ai_mode = !ai_mode;
                    restart = 1;
                    break;
                }
                if (winner != 0) continue;
                if (key == 'p' || key == 'P') {
                    paused = !paused;
                    continue;
                }
                if (paused) continue;

                if (key == 'w' || key == 'W') p1_y -= 2.2;
                else if (key == 's' || key == 'S') p1_y += 2.2;
                else if (!ai_mode && (key == KEY_UP || key == 'i' || key == 'I')) p2_y -= 2.2;
                else if (!ai_mode && (key == KEY_DOWN || key == 'k' || key == 'K')) p2_y += 2.2;
                else if (ai_mode && key == KEY_UP) p1_y -= 2.2;
                else if (ai_mode && key == KEY_DOWN) p1_y += 2.2;
            }
            if (restart) break;

            if (p1_y < 0.0) p1_y = 0.0;
            if (p1_y > FIELD_H - PADDLE_H) p1_y = FIELD_H - PADDLE_H;
            if (p2_y < 0.0) p2_y = 0.0;
            if (p2_y > FIELD_H - PADDLE_H) p2_y = FIELD_H - PADDLE_H;

            if (!paused && winner == 0) {
                if (ai_mode) {
                    double target = by - (double)PADDLE_H / 2.0;
                    double ai_speed = (vx > 0) ? 19.0 : 9.0;
                    if (p2_y < target - 0.4) p2_y += ai_speed * dt;
                    else if (p2_y > target + 0.4) p2_y -= ai_speed * dt;
                    if (p2_y < 0.0) p2_y = 0.0;
                    if (p2_y > FIELD_H - PADDLE_H) p2_y = FIELD_H - PADDLE_H;
                }

                bx += vx * dt;
                by += vy * dt;

                // Top & bottom wall bounce
                if (by <= 0.0) {
                    by = 0.0;
                    vy = fabs(vy);
                } else if (by >= FIELD_H - 1.0) {
                    by = FIELD_H - 1.0;
                    vy = -fabs(vy);
                }

                // Left paddle collision
                if (vx < 0.0 && bx <= 3.0 && bx >= 1.5 &&
                    by >= p1_y - 0.6 && by <= p1_y + PADDLE_H - 0.4) {
                    double hit = (by - (p1_y + (double)PADDLE_H / 2.0)) / ((double)PADDLE_H / 2.0);
                    double speed = hypot(vx, vy) * 1.05;
                    if (speed > 62.0) speed = 62.0;
                    double angle = hit * (50.0 * 3.14159265 / 180.0);
                    vx = speed * cos(angle);
                    vy = speed * sin(angle);
                    bx = 3.1;
                }

                // Right paddle collision
                if (vx > 0.0 && bx >= FIELD_W - 4.0 && bx <= FIELD_W - 2.5 &&
                    by >= p2_y - 0.6 && by <= p2_y + PADDLE_H - 0.4) {
                    double hit = (by - (p2_y + (double)PADDLE_H / 2.0)) / ((double)PADDLE_H / 2.0);
                    double speed = hypot(vx, vy) * 1.05;
                    if (speed > 62.0) speed = 62.0;
                    double angle = hit * (50.0 * 3.14159265 / 180.0);
                    vx = -speed * cos(angle);
                    vy = speed * sin(angle);
                    bx = FIELD_W - 4.1;
                }

                // Scoring
                if (bx < 0.0) {
                    s2++;
                    if (s2 >= WIN_SCORE) winner = 2;
                    else reset_ball(&bx, &by, &vx, &vy, 1);
                } else if (bx >= FIELD_W) {
                    s1++;
                    if (s1 >= WIN_SCORE) winner = 1;
                    else reset_ball(&bx, &by, &vx, &vy, -1);
                }
            }

            render(p1_y, p2_y, bx, by, s1, s2, ai_mode, paused, winner);
            double elapsed = now_seconds() - t;
            sleep_seconds(frame_dt - elapsed);
        }
    }

    return 0;
}

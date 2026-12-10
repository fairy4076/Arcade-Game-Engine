#define _POSIX_C_SOURCE 200809L

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/select.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define VIEW_W 56
#define VIEW_H 22
#define BIRD_X 12
#define MAX_PIPES 8
#define PIPE_W 4
#define TARGET_FPS 30

typedef struct {
    int active;
    double x;
    int gap_y;
    int gap_h;
    int scored;
} Pipe;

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

static void spawn_pipe(Pipe pipes[], double x_pos, int score) {
    for (int i = 0; i < MAX_PIPES; i++) {
        if (!pipes[i].active) {
            int gap_h = 6 - score / 15;
            if (gap_h < 4) gap_h = 4;
            int min_y = 3;
            int max_y = VIEW_H - 3 - gap_h;
            pipes[i].active = 1;
            pipes[i].x = x_pos;
            pipes[i].gap_h = gap_h;
            pipes[i].gap_y = min_y + rand() % (max_y - min_y + 1);
            pipes[i].scored = 0;
            return;
        }
    }
}

static void render(const Pipe pipes[], double bird_y, double vy, int score,
                   int best_score, int started, int paused, int game_over) {
    char grid[VIEW_H][VIEW_W];
    unsigned char col[VIEW_H][VIEW_W];

    for (int y = 0; y < VIEW_H; y++) {
        for (int x = 0; x < VIEW_W; x++) {
            grid[y][x] = ' ';
            col[y][x] = 0;
        }
    }

    // Pipes
    for (int i = 0; i < MAX_PIPES; i++) {
        if (!pipes[i].active) continue;
        int px = (int)(pipes[i].x + 0.5);
        for (int y = 0; y < VIEW_H - 1; y++) {
            if (y >= pipes[i].gap_y && y < pipes[i].gap_y + pipes[i].gap_h) continue;
            for (int dx = 0; dx < PIPE_W; dx++) {
                int gx = px + dx;
                if (gx < 0 || gx >= VIEW_W) continue;
                int is_lip = (y == pipes[i].gap_y - 1 || y == pipes[i].gap_y + pipes[i].gap_h);
                if (dx == 0 || dx == PIPE_W - 1) {
                    grid[y][gx] = '|';
                } else {
                    grid[y][gx] = is_lip ? '=' : '#';
                }
                col[y][gx] = 1; // green
            }
        }
    }

    // Ground
    for (int x = 0; x < VIEW_W; x++) {
        grid[VIEW_H - 1][x] = '=';
        col[VIEW_H - 1][x] = 2; // brown/yellow
    }

    // Bird (3 chars: (o>)
    int by = (int)(bird_y + 0.5);
    if (by >= 0 && by < VIEW_H - 1) {
        const char *sprite = game_over ? "(X>" : (vy < 0.0 ? "(^>" : "(v>");
        for (int i = 0; i < 3; i++) {
            if (BIRD_X + i < VIEW_W) {
                grid[by][BIRD_X + i] = sprite[i];
                col[by][BIRD_X + i] = game_over ? 3 : 4;
            }
        }
    }

    char buf[16384];
    int p = 0;
    p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                  "\033[H\033[1;33m=== FLAPPY BIRD ===\033[0m   Score: \033[1;32m%d\033[0m   Best: %d\033[K\n",
                  score, best_score);
    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "+");
    for (int x = 0; x < VIEW_W; x++) buf[p++] = '-';
    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "+\033[K\n");

    for (int y = 0; y < VIEW_H; y++) {
        buf[p++] = '|';
        for (int x = 0; x < VIEW_W; x++) {
            unsigned char c = col[y][x];
            if (c == 1) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[1;32m%c\033[0m", grid[y][x]);
            else if (c == 2) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[0;33m%c\033[0m", grid[y][x]);
            else if (c == 3) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[1;31m%c\033[0m", grid[y][x]);
            else if (c == 4) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[1;33m%c\033[0m", grid[y][x]);
            else buf[p++] = grid[y][x];
        }
        p += snprintf(buf + p, sizeof(buf) - (size_t)p, "|\033[K\n");
    }

    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "+");
    for (int x = 0; x < VIEW_W; x++) buf[p++] = '-';
    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "+\033[K\n");

    if (game_over) {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "\033[1;31mGAME OVER!\033[0m Press [Space/r] to play again or [q] to quit.\033[K\n");
    } else if (!started) {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "\033[1;36mPress [Space / w / Up] to flap!\033[0m  [q] Quit\033[K\n");
    } else if (paused) {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "\033[1;33mPAUSED\033[0m - Press [p] to resume or [q] to quit.\033[K\n");
    } else {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "Controls: [Space / w / Up] Flap   [p] Pause   [q] Quit\033[K\n");
    }
    write(STDOUT_FILENO, buf, (size_t)p);
}

int main(void) {
    srand((unsigned int)time(NULL));
    init_terminal();

    int best_score = 0;
    const double frame_dt = 1.0 / TARGET_FPS;

    while (!g_quit_signal) {
        Pipe pipes[MAX_PIPES] = {0};
        double bird_y = (double)(VIEW_H / 2);
        double vy = 0.0;
        int score = 0;
        int started = 0;
        int paused = 0;
        int game_over = 0;
        double spawn_dist = 0.0;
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
                if (game_over) {
                    if (key == 'r' || key == 'R' || key == ' ') {
                        restart = 1;
                        break;
                    }
                    continue;
                }
                if (key == 'p' || key == 'P') {
                    if (started) paused = !paused;
                    continue;
                }
                if (!paused && (key == ' ' || key == 'w' || key == 'W' || key == KEY_UP)) {
                    if (!started) {
                        started = 1;
                        spawn_pipe(pipes, (double)VIEW_W, score);
                        spawn_dist = 0.0;
                    }
                    vy = -11.5;
                }
            }
            if (restart) break;

            if (started && !paused && !game_over) {
                double speed = 17.0 + (double)score * 0.25;
                if (speed > 28.0) speed = 28.0;

                vy += 32.0 * dt;
                bird_y += vy * dt;

                if (bird_y < 0.0) {
                    bird_y = 0.0;
                    vy = 0.0;
                }
                if (bird_y >= (double)(VIEW_H - 1)) {
                    bird_y = (double)(VIEW_H - 2);
                    game_over = 1;
                }

                spawn_dist += speed * dt;
                if (spawn_dist >= 20.0) {
                    spawn_dist = 0.0;
                    spawn_pipe(pipes, (double)VIEW_W + 1.0, score);
                }

                int by = (int)(bird_y + 0.5);
                for (int i = 0; i < MAX_PIPES; i++) {
                    if (!pipes[i].active) continue;
                    pipes[i].x -= speed * dt;
                    int px = (int)(pipes[i].x + 0.5);

                    if (!pipes[i].scored && px + PIPE_W < BIRD_X) {
                        pipes[i].scored = 1;
                        score++;
                        if (score > best_score) best_score = score;
                    }
                    if (px + PIPE_W < 0) {
                        pipes[i].active = 0;
                        continue;
                    }

                    // Collision with bird [BIRD_X, BIRD_X + 2]
                    if (BIRD_X + 2 >= px && BIRD_X <= px + PIPE_W - 1) {
                        if (by < pipes[i].gap_y || by >= pipes[i].gap_y + pipes[i].gap_h) {
                            game_over = 1;
                        }
                    }
                }
            }

            render(pipes, bird_y, vy, score, best_score, started, paused, game_over);
            double elapsed = now_seconds() - t;
            sleep_seconds(frame_dt - elapsed);
        }
    }

    return 0;
}

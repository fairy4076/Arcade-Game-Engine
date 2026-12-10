#define _POSIX_C_SOURCE 200809L

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define MAX_ROWS 16
#define MAX_COLS 30
#define TARGET_FPS 30

typedef struct {
    int rows;
    int cols;
    int mines;
    const char *label;
} Difficulty;

static const Difficulty DIFFS[3] = {
    {9, 9, 10, "Easy (9x9, 10 mines)"},
    {16, 16, 40, "Medium (16x16, 40 mines)"},
    {16, 30, 99, "Hard (16x30, 99 mines)"}
};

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

typedef struct {
    int rows;
    int cols;
    int total_mines;
    unsigned char mine[MAX_ROWS][MAX_COLS];
    unsigned char revealed[MAX_ROWS][MAX_COLS];
    unsigned char flagged[MAX_ROWS][MAX_COLS];
    unsigned char adj[MAX_ROWS][MAX_COLS];
    int generated;
    int flags_used;
    int revealed_count;
    int lost;
    int won;
} Board;

static void place_mines(Board *b, int safe_r, int safe_c) {
    int placed = 0;
    while (placed < b->total_mines) {
        int r = rand() % b->rows;
        int c = rand() % b->cols;
        if (b->mine[r][c]) continue;
        if (abs(r - safe_r) <= 1 && abs(c - safe_c) <= 1) continue;
        b->mine[r][c] = 1;
        placed++;
    }
    for (int r = 0; r < b->rows; r++) {
        for (int c = 0; c < b->cols; c++) {
            int cnt = 0;
            for (int dr = -1; dr <= 1; dr++) {
                for (int dc = -1; dc <= 1; dc++) {
                    if (dr == 0 && dc == 0) continue;
                    int nr = r + dr, nc = c + dc;
                    if (nr >= 0 && nr < b->rows && nc >= 0 && nc < b->cols && b->mine[nr][nc]) {
                        cnt++;
                    }
                }
            }
            b->adj[r][c] = (unsigned char)cnt;
        }
    }
    b->generated = 1;
}

static void reveal_cell(Board *b, int sr, int sc) {
    if (b->lost || b->won) return;
    if (b->flagged[sr][sc] || b->revealed[sr][sc]) return;
    if (!b->generated) {
        place_mines(b, sr, sc);
    }

    if (b->mine[sr][sc]) {
        b->revealed[sr][sc] = 1;
        b->lost = 1;
        return;
    }

    int q_r[MAX_ROWS * MAX_COLS];
    int q_c[MAX_ROWS * MAX_COLS];
    int head = 0, tail = 0;

    b->revealed[sr][sc] = 1;
    b->revealed_count++;
    q_r[tail] = sr;
    q_c[tail] = sc;
    tail++;

    while (head < tail) {
        int r = q_r[head];
        int c = q_c[head];
        head++;
        if (b->adj[r][c] != 0) continue;

        for (int dr = -1; dr <= 1; dr++) {
            for (int dc = -1; dc <= 1; dc++) {
                int nr = r + dr, nc = c + dc;
                if (nr < 0 || nr >= b->rows || nc < 0 || nc >= b->cols) continue;
                if (b->revealed[nr][nc] || b->flagged[nr][nc] || b->mine[nr][nc]) continue;
                b->revealed[nr][nc] = 1;
                b->revealed_count++;
                q_r[tail] = nr;
                q_c[tail] = nc;
                tail++;
            }
        }
    }

    if (b->revealed_count == b->rows * b->cols - b->total_mines) {
        b->won = 1;
    }
}

static void chord_cell(Board *b, int r, int c) {
    if (!b->revealed[r][c] || b->adj[r][c] == 0) return;
    int flag_cnt = 0;
    for (int dr = -1; dr <= 1; dr++) {
        for (int dc = -1; dc <= 1; dc++) {
            if (dr == 0 && dc == 0) continue;
            int nr = r + dr, nc = c + dc;
            if (nr >= 0 && nr < b->rows && nc >= 0 && nc < b->cols && b->flagged[nr][nc]) {
                flag_cnt++;
            }
        }
    }
    if (flag_cnt == b->adj[r][c]) {
        for (int dr = -1; dr <= 1; dr++) {
            for (int dc = -1; dc <= 1; dc++) {
                int nr = r + dr, nc = c + dc;
                if (nr >= 0 && nr < b->rows && nc >= 0 && nc < b->cols) {
                    reveal_cell(b, nr, nc);
                }
            }
        }
    }
}

static int num_color(int n) {
    static const int cols[9] = {0, 34, 32, 31, 35, 33, 36, 37, 90};
    return (n >= 1 && n <= 8) ? cols[n] : 37;
}

static void render(const Board *b, int cur_r, int cur_c, int diff_idx, int elapsed_sec) {
    char buf[32768];
    int p = 0;

    p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                  "\033[H\033[1;36m=== MINESWEEPER ===\033[0m   %s\033[K\n",
                  DIFFS[diff_idx].label);
    p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                  "Mines left: \033[1;31m%d\033[0m   Time: \033[1;33m%03ds\033[0m   [1/2/3] Difficulty\033[K\n",
                  b->total_mines - b->flags_used, elapsed_sec);

    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "+");
    for (int c = 0; c < b->cols * 2 + 1; c++) buf[p++] = '-';
    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "+\033[K\n");

    for (int r = 0; r < b->rows; r++) {
        buf[p++] = '|';
        buf[p++] = ' ';
        for (int c = 0; c < b->cols; c++) {
            int is_cur = (r == cur_r && c == cur_c);
            const char *bg = is_cur ? "\033[7m" : "";
            const char *rst = "\033[0m";

            if (b->lost && b->mine[r][c]) {
                p += snprintf(buf + p, sizeof(buf) - (size_t)p, "%s\033[1;31m*\033[0m ", bg);
            } else if (b->flagged[r][c]) {
                p += snprintf(buf + p, sizeof(buf) - (size_t)p, "%s\033[1;33mF\033[0m ", bg);
            } else if (!b->revealed[r][c]) {
                p += snprintf(buf + p, sizeof(buf) - (size_t)p, "%s\033[0;37m#\033[0m ", bg);
            } else if (b->adj[r][c] == 0) {
                p += snprintf(buf + p, sizeof(buf) - (size_t)p, "%s.%s ", bg, rst);
            } else {
                int n = b->adj[r][c];
                p += snprintf(buf + p, sizeof(buf) - (size_t)p, "%s\033[1;%dm%d\033[0m ", bg, num_color(n), n);
            }
        }
        p += snprintf(buf + p, sizeof(buf) - (size_t)p, "|\033[K\n");
    }

    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "+");
    for (int c = 0; c < b->cols * 2 + 1; c++) buf[p++] = '-';
    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "+\033[K\n");

    if (b->won) {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "\033[1;32mYOU CLEARED THE FIELD in %ds!\033[0m Press [r] to play again or [q] to quit.\033[K\n",
                      elapsed_sec);
    } else if (b->lost) {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "\033[1;31mBOOM! Hit a mine.\033[0m Press [r] to try again or [q] to quit.\033[K\n");
    } else {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "Controls: [wasd/Arrows] Move  [Space/Enter] Reveal  [f] Flag  [c] Chord  [r] Reset  [q] Quit\033[K\n");
    }
    write(STDOUT_FILENO, buf, (size_t)p);
}

int main(void) {
    srand((unsigned int)time(NULL));
    init_terminal();

    int diff_idx = 0;
    const double frame_dt = 1.0 / TARGET_FPS;

    while (!g_quit_signal) {
        Board b;
        memset(&b, 0, sizeof(b));
        b.rows = DIFFS[diff_idx].rows;
        b.cols = DIFFS[diff_idx].cols;
        b.total_mines = DIFFS[diff_idx].mines;

        int cur_r = b.rows / 2;
        int cur_c = b.cols / 2;
        double start_time = 0.0;
        int elapsed_sec = 0;

        printf("\033[2J\033[H");
        fflush(stdout);

        while (!g_quit_signal) {
            double t = now_seconds();
            if (b.generated && !b.won && !b.lost) {
                elapsed_sec = (int)(t - start_time);
            }

            int key;
            int restart = 0;
            while ((key = read_key()) != KEY_NONE) {
                if (key == 'q' || key == 'Q') return 0;
                if (key == 'r' || key == 'R') {
                    restart = 1;
                    break;
                }
                if (key == '1' || key == '2' || key == '3') {
                    diff_idx = key - '1';
                    restart = 1;
                    break;
                }

                if (key == 'w' || key == 'W' || key == KEY_UP) {
                    if (cur_r > 0) cur_r--;
                } else if (key == 's' || key == 'S' || key == KEY_DOWN) {
                    if (cur_r < b.rows - 1) cur_r++;
                } else if (key == 'a' || key == 'A' || key == KEY_LEFT) {
                    if (cur_c > 0) cur_c--;
                } else if (key == 'd' || key == 'D' || key == KEY_RIGHT) {
                    if (cur_c < b.cols - 1) cur_c++;
                } else if (!b.won && !b.lost) {
                    if (key == ' ' || key == '\n' || key == '\r') {
                        int was_gen = b.generated;
                        reveal_cell(&b, cur_r, cur_c);
                        if (!was_gen && b.generated) start_time = now_seconds();
                    } else if (key == 'f' || key == 'F') {
                        if (!b.revealed[cur_r][cur_c]) {
                            b.flagged[cur_r][cur_c] = !b.flagged[cur_r][cur_c];
                            b.flags_used += b.flagged[cur_r][cur_c] ? 1 : -1;
                        }
                    } else if (key == 'c' || key == 'C') {
                        chord_cell(&b, cur_r, cur_c);
                    }
                }
            }
            if (restart) break;

            render(&b, cur_r, cur_c, diff_idx, elapsed_sec);
            double elapsed = now_seconds() - t;
            sleep_seconds(frame_dt - elapsed);
        }
    }

    return 0;
}

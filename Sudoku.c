#define _POSIX_C_SOURCE 200809L

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define TARGET_FPS 30

static const int CLUES_BY_DIFF[3] = {40, 32, 26};
static const char *DIFF_NAMES[3] = {"Easy", "Medium", "Hard"};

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

static int is_valid_place(const int g[9][9], int r, int c, int val) {
    for (int i = 0; i < 9; i++) {
        if (g[r][i] == val || g[i][c] == val) return 0;
    }
    int br = (r / 3) * 3;
    int bc = (c / 3) * 3;
    for (int dr = 0; dr < 3; dr++) {
        for (int dc = 0; dc < 3; dc++) {
            if (g[br + dr][bc + dc] == val) return 0;
        }
    }
    return 1;
}

static int fill_board(int g[9][9], int pos) {
    if (pos == 81) return 1;
    int r = pos / 9;
    int c = pos % 9;
    if (g[r][c] != 0) return fill_board(g, pos + 1);

    int nums[9] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    for (int i = 8; i > 0; i--) {
        int j = rand() % (i + 1);
        int tmp = nums[i];
        nums[i] = nums[j];
        nums[j] = tmp;
    }
    for (int i = 0; i < 9; i++) {
        if (is_valid_place(g, r, c, nums[i])) {
            g[r][c] = nums[i];
            if (fill_board(g, pos + 1)) return 1;
            g[r][c] = 0;
        }
    }
    return 0;
}

static void count_solutions(int g[9][9], int pos, int *count) {
    if (*count > 1) return;
    while (pos < 81 && g[pos / 9][pos % 9] != 0) pos++;
    if (pos == 81) {
        (*count)++;
        return;
    }
    int r = pos / 9, c = pos % 9;
    for (int v = 1; v <= 9; v++) {
        if (is_valid_place(g, r, c, v)) {
            g[r][c] = v;
            count_solutions(g, pos + 1, count);
            g[r][c] = 0;
            if (*count > 1) return;
        }
    }
}

static void generate_puzzle(int solution[9][9], int puzzle[9][9], int fixed[9][9], int target_clues) {
    memset(solution, 0, sizeof(int) * 81);
    fill_board(solution, 0);
    memcpy(puzzle, solution, sizeof(int) * 81);

    int cells[81];
    for (int i = 0; i < 81; i++) cells[i] = i;
    for (int i = 80; i > 0; i--) {
        int j = rand() % (i + 1);
        int tmp = cells[i];
        cells[i] = cells[j];
        cells[j] = tmp;
    }

    int clues = 81;
    for (int i = 0; i < 81 && clues > target_clues; i++) {
        int r = cells[i] / 9;
        int c = cells[i] % 9;
        int backup = puzzle[r][c];
        puzzle[r][c] = 0;

        int copy[9][9];
        memcpy(copy, puzzle, sizeof(copy));
        int sols = 0;
        count_solutions(copy, 0, &sols);
        if (sols != 1) {
            puzzle[r][c] = backup;
        } else {
            clues--;
        }
    }

    for (int r = 0; r < 9; r++) {
        for (int c = 0; c < 9; c++) {
            fixed[r][c] = (puzzle[r][c] != 0);
        }
    }
}

static int has_conflict(const int board[9][9], int r, int c) {
    int val = board[r][c];
    if (val == 0) return 0;
    for (int i = 0; i < 9; i++) {
        if (i != c && board[r][i] == val) return 1;
        if (i != r && board[i][c] == val) return 1;
    }
    int br = (r / 3) * 3, bc = (c / 3) * 3;
    for (int dr = 0; dr < 3; dr++) {
        for (int dc = 0; dc < 3; dc++) {
            int nr = br + dr, nc = bc + dc;
            if ((nr != r || nc != c) && board[nr][nc] == val) return 1;
        }
    }
    return 0;
}

static int is_solved(const int board[9][9], const int solution[9][9]) {
    for (int r = 0; r < 9; r++) {
        for (int c = 0; c < 9; c++) {
            if (board[r][c] != solution[r][c]) return 0;
        }
    }
    return 1;
}

static void render(const int board[9][9], const int fixed[9][9], const unsigned short notes[9][9],
                   int cur_r, int cur_c, int diff_idx, int note_mode, int hints_used,
                   int elapsed_sec, int solved) {
    char buf[16384];
    int p = 0;

    p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                  "\033[H\033[1;36m=== SUDOKU ===\033[0m   Difficulty: %s   Time: \033[1;33m%02d:%02d\033[0m\033[K\n",
                  DIFF_NAMES[diff_idx], elapsed_sec / 60, elapsed_sec % 60);
    p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                  "Mode: %s   Hints used: %d   [e/m/h] New Easy/Med/Hard\033[K\n",
                  note_mode ? "\033[1;33mNOTES\033[0m" : "\033[1;32mNORMAL\033[0m", hints_used);

    for (int r = 0; r < 9; r++) {
        if (r % 3 == 0) {
            p += snprintf(buf + p, sizeof(buf) - (size_t)p, "+-------+-------+-------+\033[K\n");
        }
        for (int c = 0; c < 9; c++) {
            if (c % 3 == 0) {
                buf[p++] = '|';
                buf[p++] = ' ';
            }
            int is_cur = (r == cur_r && c == cur_c);
            const char *bg = is_cur ? "\033[7m" : "";
            int v = board[r][c];
            if (v == 0) {
                char sym = (notes[r][c] != 0) ? ',' : '.';
                p += snprintf(buf + p, sizeof(buf) - (size_t)p, "%s\033[0;90m%c\033[0m ", bg, sym);
            } else if (fixed[r][c]) {
                p += snprintf(buf + p, sizeof(buf) - (size_t)p, "%s\033[1;36m%d\033[0m ", bg, v);
            } else if (has_conflict(board, r, c)) {
                p += snprintf(buf + p, sizeof(buf) - (size_t)p, "%s\033[1;31m%d\033[0m ", bg, v);
            } else {
                p += snprintf(buf + p, sizeof(buf) - (size_t)p, "%s\033[1;32m%d\033[0m ", bg, v);
            }
        }
        p += snprintf(buf + p, sizeof(buf) - (size_t)p, "|\033[K\n");
    }
    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "+-------+-------+-------+\033[K\n");

    // Show pencil notes for current cell
    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "Cell (%d,%d) notes: ", cur_r + 1, cur_c + 1);
    if (board[cur_r][cur_c] != 0 || notes[cur_r][cur_c] == 0) {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p, "-");
    } else {
        for (int d = 1; d <= 9; d++) {
            if (notes[cur_r][cur_c] & (1u << d)) {
                p += snprintf(buf + p, sizeof(buf) - (size_t)p, "%d ", d);
            }
        }
    }
    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[K\n");

    if (solved) {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "\033[1;32mPUZZLE SOLVED in %02d:%02d!\033[0m Press [r] for new puzzle or [q] to quit.\033[K\n",
                      elapsed_sec / 60, elapsed_sec % 60);
    } else {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "Controls: [wasd/Arrows] Move  [1-9] Fill  [0/x] Clear  [n] Notes  [?] Hint  [q] Quit\033[K\n");
    }
    write(STDOUT_FILENO, buf, (size_t)p);
}

int main(void) {
    srand((unsigned int)time(NULL));
    init_terminal();

    int diff_idx = 0;
    const double frame_dt = 1.0 / TARGET_FPS;

    while (!g_quit_signal) {
        int solution[9][9];
        int board[9][9];
        int fixed[9][9];
        unsigned short notes[9][9] = {0};

        generate_puzzle(solution, board, fixed, CLUES_BY_DIFF[diff_idx]);
        int cur_r = 4, cur_c = 4;
        int note_mode = 0;
        int hints_used = 0;
        int solved = 0;
        double start_t = now_seconds();
        int elapsed_sec = 0;

        while (!g_quit_signal) {
            double t = now_seconds();
            if (!solved) elapsed_sec = (int)(t - start_t);

            int key;
            int restart = 0;
            while ((key = read_key()) != KEY_NONE) {
                if (key == 'q' || key == 'Q') return 0;
                if (key == 'r' || key == 'R') {
                    restart = 1;
                    break;
                }
                if (key == 'e' || key == 'E') {
                    diff_idx = 0;
                    restart = 1;
                    break;
                }
                if (key == 'm' || key == 'M') {
                    diff_idx = 1;
                    restart = 1;
                    break;
                }
                if (key == 'h' || key == 'H') {
                    diff_idx = 2;
                    restart = 1;
                    break;
                }

                if (key == 'w' || key == 'W' || key == KEY_UP) {
                    if (cur_r > 0) cur_r--;
                } else if (key == 's' || key == 'S' || key == KEY_DOWN) {
                    if (cur_r < 8) cur_r++;
                } else if (key == 'a' || key == 'A' || key == KEY_LEFT) {
                    if (cur_c > 0) cur_c--;
                } else if (key == 'd' || key == 'D' || key == KEY_RIGHT) {
                    if (cur_c < 8) cur_c++;
                } else if (!solved) {
                    if (key == 'n' || key == 'N') {
                        note_mode = !note_mode;
                    } else if (key == '?') {
                        if (!fixed[cur_r][cur_c] && board[cur_r][cur_c] != solution[cur_r][cur_c]) {
                            board[cur_r][cur_c] = solution[cur_r][cur_c];
                            notes[cur_r][cur_c] = 0;
                            hints_used++;
                        }
                    } else if ((key == '0' || key == 'x' || key == 'X' || key == 127 || key == 8) &&
                               !fixed[cur_r][cur_c]) {
                        board[cur_r][cur_c] = 0;
                        notes[cur_r][cur_c] = 0;
                    } else if (key >= '1' && key <= '9' && !fixed[cur_r][cur_c]) {
                        int d = key - '0';
                        if (note_mode) {
                            board[cur_r][cur_c] = 0;
                            notes[cur_r][cur_c] ^= (unsigned short)(1u << d);
                        } else {
                            board[cur_r][cur_c] = d;
                            notes[cur_r][cur_c] = 0;
                        }
                    }
                    if (is_solved(board, solution)) solved = 1;
                }
            }
            if (restart) break;

            render(board, fixed, notes, cur_r, cur_c, diff_idx, note_mode, hints_used, elapsed_sec, solved);
            double elapsed = now_seconds() - t;
            sleep_seconds(frame_dt - elapsed);
        }
    }

    return 0;
}

#define _POSIX_C_SOURCE 200809L

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define BOARD_W 10
#define BOARD_H 20
#define TARGET_FPS 30

// 7 Tetrominoes x 4 rotations x 4x4 bitmask
static const unsigned short SHAPES[7][4] = {
    // I
    {0x0F00, 0x2222, 0x00F0, 0x4444},
    // O
    {0x6600, 0x6600, 0x6600, 0x6600},
    // T
    {0x4E00, 0x4640, 0x0E40, 0x4C40},
    // S
    {0x6C00, 0x4620, 0x06C0, 0x8C40},
    // Z
    {0xC600, 0x2640, 0x0C60, 0x4C80},
    // J
    {0x8E00, 0x6440, 0x0E20, 0x44C0},
    // L
    {0x2E00, 0x4460, 0x0E80, 0xC440}
};

// ANSI colors 1..7
static const int PIECE_COLORS[7] = {
    36, // I: cyan
    33, // O: yellow
    35, // T: magenta
    32, // S: green
    31, // Z: red
    34, // J: blue
    91  // L: bright red/orange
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

static int cell_filled(int type, int rot, int r, int c) {
    unsigned short mask = SHAPES[type][rot & 3];
    int bit = 15 - (r * 4 + c);
    return (mask >> bit) & 1;
}

static int fits(const int board[BOARD_H][BOARD_W], int type, int rot, int px, int py) {
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            if (!cell_filled(type, rot, r, c)) continue;
            int bx = px + c;
            int by = py + r;
            if (bx < 0 || bx >= BOARD_W || by >= BOARD_H) return 0;
            if (by >= 0 && board[by][bx] != 0) return 0;
        }
    }
    return 1;
}

static void shuffle_bag(int bag[7]) {
    for (int i = 0; i < 7; i++) bag[i] = i;
    for (int i = 6; i > 0; i--) {
        int j = rand() % (i + 1);
        int tmp = bag[i];
        bag[i] = bag[j];
        bag[j] = tmp;
    }
}

static int next_from_bag(int bag[7], int *bag_idx) {
    if (*bag_idx >= 7) {
        shuffle_bag(bag);
        *bag_idx = 0;
    }
    return bag[(*bag_idx)++];
}

static int clear_lines(int board[BOARD_H][BOARD_W]) {
    int cleared = 0;
    for (int y = BOARD_H - 1; y >= 0; y--) {
        int full = 1;
        for (int x = 0; x < BOARD_W; x++) {
            if (board[y][x] == 0) {
                full = 0;
                break;
            }
        }
        if (full) {
            cleared++;
            for (int yy = y; yy > 0; yy--) {
                memcpy(board[yy], board[yy - 1], sizeof(board[yy]));
            }
            memset(board[0], 0, sizeof(board[0]));
            y++;
        }
    }
    return cleared;
}

static void render_mini_piece(char *out, int *pos, size_t cap, int type, int row) {
    if (type < 0) {
        *pos += snprintf(out + *pos, cap - (size_t)*pos, "        ");
        return;
    }
    int color = PIECE_COLORS[type];
    for (int c = 0; c < 4; c++) {
        if (cell_filled(type, 0, row, c)) {
            *pos += snprintf(out + *pos, cap - (size_t)*pos, "\033[1;%dm[]\033[0m", color);
        } else {
            *pos += snprintf(out + *pos, cap - (size_t)*pos, "  ");
        }
    }
}

static void render(const int board[BOARD_H][BOARD_W], int cur_type, int cur_rot,
                   int cur_x, int cur_y, int ghost_y, int next_type, int hold_type,
                   int score, int best_score, int lines, int level,
                   int paused, int game_over) {
    char buf[24576];
    int p = 0;
    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[H\033[1;36m=== TETRIS ===\033[0m\033[K\n");
    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "+");
    for (int x = 0; x < BOARD_W * 2; x++) buf[p++] = '-';
    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "+\033[K\n");

    for (int y = 0; y < BOARD_H; y++) {
        buf[p++] = '|';
        for (int x = 0; x < BOARD_W; x++) {
            int val = board[y][x];
            int is_active = 0;
            int is_ghost = 0;

            int lr = y - cur_y;
            int lc = x - cur_x;
            if (lr >= 0 && lr < 4 && lc >= 0 && lc < 4 && cell_filled(cur_type, cur_rot, lr, lc)) {
                is_active = 1;
            } else {
                int gr = y - ghost_y;
                if (gr >= 0 && gr < 4 && lc >= 0 && lc < 4 && cell_filled(cur_type, cur_rot, gr, lc)) {
                    is_ghost = 1;
                }
            }

            if (is_active) {
                p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[1;%dm[]\033[0m", PIECE_COLORS[cur_type]);
            } else if (val > 0) {
                p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[1;%dm[]\033[0m", PIECE_COLORS[val - 1]);
            } else if (is_ghost && !game_over) {
                p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[0;90m..\033[0m");
            } else {
                buf[p++] = ' ';
                buf[p++] = ' ';
            }
        }
        buf[p++] = '|';

        if (y == 1) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "   \033[1mNEXT:\033[0m");
        else if (y >= 2 && y <= 5) {
            p += snprintf(buf + p, sizeof(buf) - (size_t)p, "   ");
            render_mini_piece(buf, &p, sizeof(buf), next_type, y - 2);
        } else if (y == 7) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "   \033[1mHOLD:\033[0m");
        else if (y >= 8 && y <= 11) {
            p += snprintf(buf + p, sizeof(buf) - (size_t)p, "   ");
            render_mini_piece(buf, &p, sizeof(buf), hold_type, y - 8);
        } else if (y == 13) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "   Level: \033[1;33m%d\033[0m", level);
        else if (y == 14) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "   Lines: %d", lines);
        else if (y == 15) p += snprintf(buf + p, sizeof(buf) - (size_t)p, "   Best : %d", best_score);

        p += snprintf(buf + p, sizeof(buf) - (size_t)p, "\033[K\n");
    }

    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "+");
    for (int x = 0; x < BOARD_W * 2; x++) buf[p++] = '-';
    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "+\033[K\n");
    p += snprintf(buf + p, sizeof(buf) - (size_t)p, "Score: \033[1;32m%d\033[0m\033[K\n", score);

    if (game_over) {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "\033[1;31mGAME OVER!\033[0m Press [r] to restart or [q] to quit.\033[K\n");
    } else if (paused) {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "\033[1;33mPAUSED\033[0m - Press [p] to resume or [q] to quit.\033[K\n");
    } else {
        p += snprintf(buf + p, sizeof(buf) - (size_t)p,
                      "Controls: [a/d] Move  [w] Rotate  [s] Soft Drop  [Space] Hard Drop  [c] Hold  [q] Quit\033[K\n");
    }
    write(STDOUT_FILENO, buf, (size_t)p);
}

int main(void) {
    srand((unsigned int)time(NULL));
    init_terminal();

    int best_score = 0;
    const double frame_dt = 1.0 / TARGET_FPS;

    while (!g_quit_signal) {
        int board[BOARD_H][BOARD_W] = {0};
        int bag[7];
        int bag_idx = 7;
        int cur_type = next_from_bag(bag, &bag_idx);
        int next_type = next_from_bag(bag, &bag_idx);
        int hold_type = -1;
        int hold_used = 0;
        int cur_rot = 0;
        int cur_x = 3;
        int cur_y = -1;
        int score = 0;
        int lines = 0;
        int level = 1;
        int paused = 0;
        int game_over = 0;
        double grav_acc = 0.0;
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
                if (game_over) continue;
                if (key == 'p' || key == 'P') {
                    paused = !paused;
                    continue;
                }
                if (paused) continue;

                if (key == 'a' || key == 'A' || key == KEY_LEFT) {
                    if (fits(board, cur_type, cur_rot, cur_x - 1, cur_y)) cur_x--;
                } else if (key == 'd' || key == 'D' || key == KEY_RIGHT) {
                    if (fits(board, cur_type, cur_rot, cur_x + 1, cur_y)) cur_x++;
                } else if (key == 'w' || key == 'W' || key == KEY_UP) {
                    int nrot = (cur_rot + 1) & 3;
                    static const int kicks[5] = {0, -1, 1, -2, 2};
                    for (int k = 0; k < 5; k++) {
                        if (fits(board, cur_type, nrot, cur_x + kicks[k], cur_y)) {
                            cur_rot = nrot;
                            cur_x += kicks[k];
                            break;
                        }
                    }
                } else if (key == 's' || key == 'S' || key == KEY_DOWN) {
                    if (fits(board, cur_type, cur_rot, cur_x, cur_y + 1)) {
                        cur_y++;
                        score += 1;
                        grav_acc = 0.0;
                    }
                } else if (key == 'c' || key == 'C') {
                    if (!hold_used) {
                        if (hold_type < 0) {
                            hold_type = cur_type;
                            cur_type = next_type;
                            next_type = next_from_bag(bag, &bag_idx);
                        } else {
                            int tmp = cur_type;
                            cur_type = hold_type;
                            hold_type = tmp;
                        }
                        cur_rot = 0;
                        cur_x = 3;
                        cur_y = -1;
                        hold_used = 1;
                        grav_acc = 0.0;
                    }
                } else if (key == ' ') {
                    int drop_dist = 0;
                    while (fits(board, cur_type, cur_rot, cur_x, cur_y + 1)) {
                        cur_y++;
                        drop_dist++;
                    }
                    score += drop_dist * 2;
                    grav_acc = 99.0; // lock immediately
                }
            }
            if (restart) break;

            if (!paused && !game_over) {
                double fall_interval = 0.72 - (double)(level - 1) * 0.06;
                if (fall_interval < 0.09) fall_interval = 0.09;
                grav_acc += dt;

                if (grav_acc >= fall_interval) {
                    grav_acc = 0.0;
                    if (fits(board, cur_type, cur_rot, cur_x, cur_y + 1)) {
                        cur_y++;
                    } else {
                        // Lock piece
                        for (int r = 0; r < 4; r++) {
                            for (int c = 0; c < 4; c++) {
                                if (!cell_filled(cur_type, cur_rot, r, c)) continue;
                                int bx = cur_x + c;
                                int by = cur_y + r;
                                if (by < 0) {
                                    game_over = 1;
                                } else if (bx >= 0 && bx < BOARD_W && by < BOARD_H) {
                                    board[by][bx] = cur_type + 1;
                                }
                            }
                        }

                        if (!game_over) {
                            int cleared = clear_lines(board);
                            static const int pts[5] = {0, 100, 300, 500, 800};
                            if (cleared > 0) {
                                score += pts[cleared] * level;
                                lines += cleared;
                                level = 1 + lines / 10;
                            }
                            if (score > best_score) best_score = score;

                            cur_type = next_type;
                            next_type = next_from_bag(bag, &bag_idx);
                            cur_rot = 0;
                            cur_x = 3;
                            cur_y = -1;
                            hold_used = 0;
                            if (!fits(board, cur_type, cur_rot, cur_x, cur_y)) {
                                game_over = 1;
                            }
                        }
                    }
                }
            }

            if (score > best_score) best_score = score;
            int ghost_y = cur_y;
            while (fits(board, cur_type, cur_rot, cur_x, ghost_y + 1)) {
                ghost_y++;
            }

            render(board, cur_type, cur_rot, cur_x, cur_y, ghost_y,
                   next_type, hold_type, score, best_score, lines, level, paused, game_over);
            double elapsed = now_seconds() - t;
            sleep_seconds(frame_dt - elapsed);
        }
    }

    return 0;
}

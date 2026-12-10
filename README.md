# Arcade-Game-Engine

A collection of classic and custom arcade and puzzle games written in C that run purely in the terminal using FPS-based game loops for smooth, flicker-free gameplay.

Each game is a self-contained `.c` source file using only standard C11 and POSIX terminal APIs (`termios`, `select`, `clock_gettime`, `nanosleep`)—zero external libraries required.

## Quick Start

### Build all games with `make`
```bash
make
```
Run any game from `build/`:
```bash
./build/AsteroidShooter
./build/Tetris
```

### Compile a single game standalone
```bash
gcc -std=c11 -O2 AsteroidShooter.c -o AsteroidShooter
./AsteroidShooter
```
*(For `Pong.c`, include `-lm` on Linux: `gcc -std=c11 -O2 Pong.c -o Pong -lm`.)*

---

## Games Included

### 1. Asteroid Shooter (`AsteroidShooter.c`)
```text
+----------------------------------+
|  (3)                             |
| {9}            (8)               |
|     {7}                          |
|   (1)             {4}            |
|               {8}    (5)         |
|  {7}      |                      |
|     (8)   ^                      |
+----------------------------------+
Health: 3   Score: 1
```
A fast-paced, console-based space shooter. Pilot your spaceship to destroy incoming asteroids marked by their remaining health.

- **Controls:** `a` / `d` or Arrow Keys (move), `w` / `Space` / Up (shoot), `p` (pause), `r` (restart), `q` (quit)
- **Key Features:**
  - Dynamic asteroid spawning with variable health (`1–9`) and scaling speed
  - Bullet collision detection and scoring
  - Real-time player movement and health tracking

---

### 2. Tetris (`Tetris.c`)
```text
+--------------------+
|                    |   NEXT:
|                    |     [][]
|        [][]        |     [][]
|        [][]        |
|                    |   HOLD:
|      []    [][][]  |
|  []  []    [][]    |   Level: 1
|  [][][][][][][][]  |   Lines: 3
+--------------------+
Score: 300
```
The classic tile-matching puzzle game rendered with color-coded `[]` blocks.

- **Controls:** `a` / `d` or Left/Right (move), `w` / Up (rotate with wall-kicks), `s` / Down (soft drop), `Space` (hard drop), `c` (hold piece), `p` (pause), `r` (restart), `q` (quit)
- **Key Features:**
  - 7-bag piece randomizer, ghost piece preview, Next & Hold slots
  - Wall-kick rotation and level speed progression

---

### 3. Terminal Dash (`Dash.c`)
A Geometry Dash-inspired side-scrolling obstacle runner with jump physics, spikes, tall blocks, and elevated platforms.

- **Controls:** `Space` / `w` / Up (jump), `p` (pause), `r` (restart), `q` (quit)
- **Key Features:**
  - Smooth FPS gravity & platform landing physics
  - Attempt counter, distance tracker, and progressive speed

---

### 4. Flappy Bird (`FlappyBird.c`)
Guide the bird through procedurally generated pipe gaps using precise flap timing.

- **Controls:** `Space` / `w` / Up (flap), `p` (pause), `r` (restart), `q` (quit)
- **Key Features:**
  - Gravity & impulse physics with narrowing gaps as score increases
  - Session high-score tracking

---

### 5. Pong (`Pong.c`)
Classic arcade table tennis supporting both **1-Player vs AI** and **2-Player Local** modes.

- **Controls:** Player 1 `w` / `s` (or Up/Down in 1P mode), Player 2 Up/Down or `i` / `k`, `m` (toggle 1P AI / 2P Local), `p` (pause), `r` (rematch), `q` (quit)
- **Key Features:**
  - Sub-cell floating-point ball physics with angle-based paddle deflection
  - Volley speed escalation and first-to-7 match scoring

---

### 6. Highway Racer (`Racer.c`)
A 4-lane top-down terminal car racer with oncoming traffic, fuel pickups (`$`), and speed control.

- **Controls:** `a` / `d` or Left/Right (steer lanes), `w` / `s` or Up/Down (accelerate/brake), `p` (pause), `r` (restart), `q` (quit)
- **Key Features:**
  - Dynamic traffic spawning and speed-dependent fuel consumption
  - Real-time speedometer, fuel gauge, and score tracking

---

### 7. Snake (`Snake.c`)
The timeless arcade classic with optional solid or wrap-around walls and timed bonus pickups (`$`).

- **Controls:** `w`/`a`/`s`/`d` or Arrow Keys (move), `m` (toggle Solid/Wrap walls), `p` (pause), `r` (restart), `q` (quit)
- **Key Features:**
  - Anti-reversal input handling and smooth speed scaling
  - Timed high-value bonus items every 5 regular pickups

---

### 8. Minesweeper (`Minesweeper.c`)
Terminal Minesweeper with three classic board sizes, flood-fill reveal, chording, and first-move safety.

- **Controls:** `w`/`a`/`s`/`d` or Arrow Keys (move cursor), `Space`/`Enter` (reveal), `f` (flag), `c` (chord reveal), `1`/`2`/`3` (Easy/Medium/Hard), `r` (reset), `q` (quit)
- **Key Features:**
  - Guaranteed safe first click and BFS flood-fill for empty regions
  - Live mine counter and elapsed timer

---

### 9. Sudoku (`Sudoku.c`)
Playable 9×9 Sudoku with an on-the-fly unique-solution puzzle generator, pencil notes, conflict highlighting, and hints.

- **Controls:** `w`/`a`/`s`/`d` or Arrow Keys (move), `1–9` (enter digit / toggle note), `0`/`x`/`Backspace` (clear), `n` (toggle Notes mode), `?` (hint), `e`/`m`/`h` (new Easy/Medium/Hard puzzle), `r` (new puzzle), `q` (quit)
- **Key Features:**
  - Backtracking generator guaranteeing a unique solution
  - Live conflict detection, pencil marks, timer, and hint support

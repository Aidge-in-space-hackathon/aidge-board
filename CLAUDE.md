# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this repo is

On-board image compression for the PYNQ-Z2 (Zynq-7020: 2x Cortex-A9 + FPGA, PetaLinux), Challenge Aidge "AIDGE IN SPACE". Model: bmshj2018 factorized, N=128, M=192, 3x64x64 tiles, trained in `aidge-train`. Two independent paths:

- **Final encoder** (`encodeur/` + `fpga/`): hand-written C and Verilog, INT8, entropy coding included, 12.7 ms per tile. Its input is a `.pt` checkpoint, not ONNX.
- **Aidge reference** (`scripts/` + `harness/`): ONNX -> Aidge 0.11.2 C++ -> ARM binary, float, 1551 ms per tile (GCC 13; about 1900 with GCC 11). Model: `pret_a_tester/modele/ft115_encodeur.onnx`. `plateforme/` tests this kind of binary only.

`locod/` holds the LoCod (C to HLS) experiments that led to the final engine. The README (French) is the public presentation: the GitHub repo is **public**. Code, comments, CLI output and commit messages are in French, without em dashes.

## Final encoder

```sh
sh encodeur/compiler.sh                                             # -> build/bin (arm-linux-gnueabihf-gcc)
python -m pytest tests                                              # encoder tests need the ARM gcc and qemu-arm-static (skipped otherwise)
python encodeur/outils/exporter.py x.pt --cible fpga|cpu --kodak data/kodak --sortie build/final
python encodeur/outils/images.py dossier images.bin
python encodeur/outils/bilan.py x.pt sortie.ais images.bin [--csv f] [--planche f.png]
fpga/simuler.sh                                                     # must print TOUT EXACT twice
FPGA=/tools fpga/synthese.sh [seed=2] [freq=100]                    # open tools only, see locod/README.md
```

- Python tools import `aidge_in_space` from the AIDGE-IN-SPACE repo (sibling folder or `AIDGE_IN_SPACE`).
- `encodeur_fpga.c`: a driver thread (FPGA commands) and worker threads (CPU steps) advance several batches at once; even stages run on the CPU, odd ones on the FPGA. `-DEMUL` replaces the engine with a C model: keep it in sync with `moteur.v`.
- The FPGA reads physical memory: `reserve()` finds one contiguous block per tile through `/proc/self/pagemap` and maps it cached via `/dev/mem`; coherency relies on the ACP port. Never go back to a single large block: it fails when memory is fragmented.
- `moteur.v` weight format: rows of 256 bytes, two weights per DSP, the second one minus 1 when the first is negative (`lignes()` in `exporter.py`).
- Clock: 90.9 MHz (set by `lancer.sh`). Exact at 100 MHz, wrong at 111 MHz despite nextpnr reporting 117.
- `lancer.sh` arms the hardware watchdog: the board reboots if it hangs. With the example images it also compares the output to `reference.ais` and must end with "VÉRIFIÉ". `DIVISEUR=13` lowers the clock to 76.9 MHz.
- After any change, the 8-tile output must stay identical to `pret_a_tester/fpga/reference.ais`, in emulation and on the board.
- `params.bin` differs between the CPU and FPGA encoders.

## Aidge reference commands

The toolchain (Aidge, ARM cross g++, qemu-user) is meant to run in Docker; the scripts assume it.

```sh
docker build -t aidge-board .
# Full chain: export -> host build -> ARM build -> onnxruntime reference -> host-vs-reference check
docker run --rm -v "${PWD}:/w" -w /w aidge-board sh scripts/pipeline.sh models/<encodeur>.onnx <nom>

# Individual steps (run inside the container, from repo root)
python3 scripts/export_aidge.py models/x.onnx --tile 3 64 64 --out build/<nom>
sh scripts/build.sh build/<nom> host|arm     # host = sanity check on PC; arm = static cross build
python3 scripts/carte.py tuiles data/tuiles --out build/tuiles.bin
python3 scripts/carte.py ref models/x.onnx build/tuiles.bin --out build/<nom>.ref.bin

# On the PC, with the board reachable (AIDGE_CARTE_HOTE, default root@192.168.0.13; AIDGE_CARTE_CLE = SSH key)
python scripts/carte.py run build/<nom>/encodeur_arm build/tuiles.bin --nom <nom>   # appends to resultats/mesures.csv
python scripts/carte.py comparer resultats/<nom>/sortie.bin build/<nom>.ref.bin     # % identical rounded latents
```

Model correctness of this path is the `comparer` step (target: 100 % identical symbols vs onnxruntime). `pret_a_tester/flottant_ft98/` is a prebuilt smoke test (`tester_carte.ps1` on Windows). The ARM binary can be run on the PC under `qemu-arm-static` for emulated verification.

## Aidge reference architecture

- `scripts/export_aidge.py` loads the ONNX with `aidge_onnx`, runs `aidge_core.export_utils.export` (fp32, NCHW, `target="host"`, `compile=False`) with the tile size frozen by a sample input, and writes an export folder containing `dnn/` sources and `.aidge-export.json` (manifest with input/output dims).
- `scripts/build.sh` reads `N_IN` / `N_OUT` from that manifest and compiles `harness/bench_main.cpp` together with every `dnn/**/*.cpp` of the export, passing the sizes as `-DN_IN/-DN_OUT`. `arm` uses `arm-linux-gnueabihf-g++` (override with `CXX`, e.g. a PetaLinux SDK) with `-mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -static` (static to avoid glibc mismatch with PetaLinux).
- `harness/bench_main.cpp` is the on-board bench: `./encodeur entree.bin sortie.bin [iterations=20] [echauffement=2]`; reads K float32 tiles, times each inference, writes latents, and prints a JSON object as the **last stdout line** : `carte.py run` parses that line, so keep it last and valid.
- `scripts/carte.py` is the PC-side tool (subcommands `tuiles`, `ref`, `run`, `comparer`) using ssh/scp. Remote dir (`DOSSIER_CARTE`) and tile shape (`TUILE`) are constants at the top. Binary file formats are raw float32 NCHW, tiles scaled to 0..1.

## Aidge-board (test platform)

`docker compose up --build` → http://localhost:7870 (services `interface` and `carte-simulee`); without Docker: `pip install -r plateforme/requirements.txt && python -m plateforme.app` (real board only).

- `plateforme/app.py` (Gradio UI, `lancer()` is the generator behind a run), `cibles.py` (ssh/scp, per-target lock, stop, cleanup), `donnees.py` (ELF/zip/image checks, tiling, accuracy vs onnxruntime), `mesures.py` (CSV), `simulateur/` (sshd + `qemu-arm-static`, keys created at start by `entree.sh`).
- Real and simulated targets share one code path: the remote command prefixes the binary with `$(command -v qemu-arm-static)`, empty on the board. `etat()` refuses a target whose nature does not match the UI choice.
- Security rules to keep: remote commands contain only constants, integers and a generated id; remote work stays in `/tmp/aidge-board/<id>`; key-only SSH, no password; UI published on 127.0.0.1; simulator on an internal network with no published port.
- `resultats/mesures.csv` is shared with `scripts/carte.py`, which appends rows by position: new columns go **at the end** of `mesures.COLONNES`, and `COLONNES_CARTE` must follow the JSON order of `bench_main.cpp`.
- Simulated timings are never representative: keep the « émulé » label. bpp and PSNR are not measured here.
- Env vars: `AIDGE_CARTE_HOTE`, `AIDGE_CARTE_CLE`, `AIDGE_CARTE_HOTES_CONNUS`, `AIDGE_SIM_HOTE/PORT/CLES`, `AIDGE_BOARD_RACINE/ECOUTE/PORT`.
- `plateforme/Dockerfile` is the UI image; the root `Dockerfile` is the Aidge/cross-compile toolchain. `.dockerignore` is an allow-list (`requirements.txt`, `plateforme/`).

## Gotchas

- `viveris-test/` is a private dataset: git-ignored, never publish its images (the 8 tiles of `data/tuiles` are the only public ones). `build/cle_carte` is the board's SSH key.
- On `viveris-test`, only quote models trained with `splits/viveris.json`: ft98 and its siblings saw most test tiles during training.
- `build/`, `resultats/` and `models/*.onnx` are git-ignored (models are not versioned).
- Tile size is baked into the export; changing it means re-exporting and updating `TUILE` in `carte.py`.
- The USB serial console on the board is only for debugging (≈11 KB/s); all transfers go over Ethernet.

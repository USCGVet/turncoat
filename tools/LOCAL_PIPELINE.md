# Turncoat Local Asset Pipeline (Windows + RTX 4090)

Everything below runs **locally at \$0** on this PC (`RTX 4090 24 GB`, `FFmpeg 8.1.2`, `Blender 5.2.2 LTS`, `WSL2 Ubuntu-22.04`).

> **License rule:** Only use green-lit tools below for assets committed under `assets/`. Do **not** pull outputs from `Breeze-TTS-2` (non-commercial), `VibeVoice-1.5B` (research-only disclaimers/watermarks), or `chatterbox` (retired) into the public Turncoat repo.

## Verified Ready Tools

| Category | Tool / Model | Location / Venv | License | Verified Status |
|---|---|---|---|---|
| **3D Editing & glTF Export** | Blender **5.2.2 LTS** + `blender-mcp` (protocol 23) | `C:\Users\carbo\AppData\Local\Programs\Blender\blender-5.2.2-windows-x64\blender.exe` | GPL (tool) — your meshes are yours | Headless glTF export OK (`0.013 s`) |
| **SFX / Foley** | **Stable Audio 3 `small-sfx`** | `C:\StableAudio\env\Scripts\python.exe` (`torch 2.7.1+cu128`) | MIT code / Stability AI Community weights *(free < \$1M/yr rev)* | Smoke test OK (`2.5 s` WAV in `< 0.5 s`) |
| **Voice / Radio Callouts** | **Qwen3-TTS `1.7B-CustomVoice`** *(9 speakers + style `instruct`)* | `C:\TurncoatTools\qwen3-tts\Scripts\python.exe` (`torch 2.7.1+cu128`, `hf-hub 0.36.2`) | **Apache 2.0** | Smoke test OK (`4.4 s` radio line) |
| **Music & Stingers** | **ACE-Step 1.5** | `C:\GithubProjs\ace-step-music\.venv\Scripts\python.exe` (`torch 2.7.1+cu128`) | **MIT** | Import OK, checkpoints cached |
| **Character Motion** | **NVIDIA Kimodo-SOMA-RP-v1.2** *(700 hr mocap)* | `C:\Kimodo\env\Scripts\python.exe` (`torch 2.7.1+cu128`) | Apache 2.0 repo / NVIDIA Open Model *(commercially friendly)* | Import OK, weights cached |
| **Audio Post-Processing** | `tools/audio_post.py` (FFmpeg 8.1.2) | System Python 3.11 + `ffmpeg` | Original project script | Trim / radio filter / norm / loop OK |
| **3D Generation** | **Microsoft `TRELLIS.2`** | WSL2 `Ubuntu-22.04`: `~/TRELLIS.2/.venv` (`CUDA 12.4`, `torch 2.6.0+cu124`) | **MIT** | All extensions verified (`TRELLIS2_ALL_OK`: `flash_attn`, `nvdiffrast`, `nvdiffrec`, `CuMesh`, `FlexGEMM`, `o_voxel`) |

## Blender MCP Quick Note
The `blender_mcp.py` addon file is updated to protocol 23 on disk. When you want interactive visual editing, open **Blender 5.2.2 LTS** → **Preferences → Add-ons → disable & re-enable `Interface: MCP for Blender`** → **3D Viewport sidebar (`N`) → MCP for Blender → Start MCP Server**.

## Quick Post-Process Examples
```powershell
# Dry mono 48 kHz SFX (trim silence, normalize peak, short fade out)
python tools\audio_post.py raw.wav clean.wav --mono --rate 48000 --trim --norm -1.0 --fade-out 0.1

# Tactical radio voice filter (380-3200 Hz bandpass + compression + light grit)
python tools\audio_post.py voice.wav radio.wav --mono --rate 24000 --trim --radio --norm -3.0

# Seamless ambient/engine loop (1.5 s tail-to-head crossfade)
python tools\audio_post.py bed.wav loop.wav --rate 44100 --loop-xfade 1.5 --norm -6.0
```

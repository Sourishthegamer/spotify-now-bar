# Spotify Now Bar for Windows

A lightweight, native **Samsung One UI 7–style floating Now Bar** built exclusively for **Spotify on Windows 11**. Written in pure C++ as a standalone ~1.36 MB executable—zero Python, Electron, or Rainmeter overhead, using ~0% CPU when hidden.

## Demo

<!-- Drag & drop your single v2.0.0 .mp4 screen recording here in GitHub's web editor (or upload it to assets/demo-v2.mp4) -->
<video src="assets/demo-v2.mp4" controls></video>

## Screenshots

| **Compact Pill (Auto-Peek)** | **Expanded Player (Card Visualizer)** |
| :---: | :---: |
| ![Compact Pill](assets/compact-pill.png) | ![Expanded Card](assets/expanded-card.png) |
| **Vertical Docked Mode** | **Visualizer Control Panel** |
| ![Vertical Mode](assets/vertical-mode.png) | ![Visualizer Controls](assets/visualizer-controls.png) |
| **Playlists & Library Drawer** | **Podcast Mode** |
| ![Playlists Drawer](assets/playlists-drawer.png) | ![Podcast Mode](assets/podcast-mode.png) |

## Features

- **Native C++ Standalone Binary (~1.36 MB):** Zero external runtime dependencies; launches silently with near-zero idle footprint.
- **4-Edge Magnetic Docking & Vertical Mode:** Drag the card anywhere to float freely or snap to **Top, Bottom, Left, or Right** screen edges. Docking Left/Right switches automatically to a dedicated vertical layout with rotated marquee text.
- **13 Real-Time Audio Visualizers:** Driven by live per-app Windows Core Audio metering locked strictly to `Spotify.exe` (with a rhythmic fallback):
  - **7 Compact Pill Styles:** Peak-Hold Spectrum (9-Bar), Harmonic Glow Bars (7-Bar), Liquid Silk Ribbon, Frosted Glass Capsules, Floating Luminous Pearls, Breathing Cover Aura, and Mirrored Liquid Droplets.
  - **6 Expanded Card Ambient Styles:** Silk Horizon Waves, Ambient Glass Spectrum, Reactive Cover Halo, Glass Sound Ripples, Luminous Bokeh Pearls, and Mirrored Liquid Horizon.
- **Dedicated Visualizer Control Panel:** Tune Card Glow Intensity and Beat Sensitivity live with a real-time audio level meter and instant pill/card preview buttons.
- **Tactile Spring & Jiggle Physics:** Horizontal skip/seek jiggle, squishy Play/Pause button bounce, elastic swipe snap-back, and staggered drawer row cascades.
- **Dynamic Album-Art Tinting:** Extracts vibrant accent colors from every cover and crossfades the frosted glass glow.
- **Animated Wavy Progress Slider:** Squiggly One UI-style progress bar while playing that flattens smoothly when paused or scrubbing.
- **Swipeable Drawer (Queue • Liked • Playlists • Search):**
  - **Queue:** Slide right (`→`) to play now, slide left (`←`) to remove & auto-skip.
  - **Liked / Playlists / Search:** Click to play, slide right (`→`) to add to queue, slide left (`←`) to save/unlike.
- **Hover Volume Capsule:** Hover the speaker icon (or scroll anywhere on the bar) to adjust Spotify's app volume independently of Windows master volume.
- **Podcast Mode:** Automatically switches to `-10s` / `+10s` (hold `Shift` for `±30s`), playback speed controls, and `H:MM:SS` timestamps when playing podcasts.
- **Smart Windows Integration & Settings Panel:** Stays completely hidden when Spotify is closed, pauses hover triggers in fullscreen apps/games, double-click cover art to focus Spotify, and includes a dark-glass **Settings** window with **Start with Windows**.

## Quick Start

### Option 1: Download & Run (Recommended)
1. Download **`SpotifyNowBar.exe`** (or `SpotifyNowBar_Win64.zip`) from the [Releases](https://github.com/Sourishthegamer/spotify-now-bar/releases) page.
2. Run `SpotifyNowBar.exe`—works immediately in local SMTC mode with zero setup.

### Option 2: Build from Source
1. Clone the repository:
   ```bash
   git clone https://github.com/Sourishthegamer/spotify-now-bar
   cd spotify-now-bar
   ```
2. Run `build.bat` to compile `SpotifyNowBar.cpp` into `SpotifyNowBar.exe`.

## Optional: Link Spotify Web API (Unlocks Heart, Shuffle, Repeat, Queue, Playlists, Search & Volume)

1. Go to the Spotify Developer Dashboard (`developer.spotify.com/dashboard`) and click **Create App**.
2. Set **Redirect URI** to `127.0.0.1:8888/callback` (with `http://` prefix) and check **Web API**.
3. Under **Settings → User Management**, add your Spotify account email.
4. Copy your **Client ID**, right-click the green tray icon → **Connect / Re-link Spotify Web API...**, paste it in, and authorize in your browser.

## License

MIT

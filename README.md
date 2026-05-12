# Sepctrogram overlay

A lightweight real‑time audio visualizer built in C++ using:

- WASAPI loopback capture
- A lock‑free SPSC queue for audio buffering
- FFTW for fast frequency analysis
- A custom layered window overlay for rendering

The visualizer processes 48 kHz audio in small blocks, performs a 512‑point FFT, and displays frequency‑domain energy using log‑scaled bands with higher resolution in the low‑frequency range.

![Sepctrogram GIF](./spectrogram.gif)


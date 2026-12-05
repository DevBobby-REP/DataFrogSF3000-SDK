# SF3000-SDK 

**--Console Specifications--**
- Mips32r2 / Mips74Kc-Kf
- SoC HIChip 16xx
- Display 854x480
- Ram ~170MB
- 3D accelerator | NO
- 2D accelerator | HIChip Graphics Engine (HCGE / GE)
- OS HCRTOS (Based on FREE RTOS) After loading HCRTOS, the Linux kernel is loaded.
- BootLoader SPI NOR Flash

Lightweight C SDK and hardware drivers for **Data Frog SF3000** (MIPS 74Kc):
- **VIDEO (`DRAWSF3000`)**: Hardware-accelerated 2D screen rotation & blitting via `/dev/ge` (`libge.so`), ring-buffered framebuffer, and VSync.
- **AUDIO (`sf3000_audio`)**: `/dev/auddec` & `/dev/sndC0i2so` audio output with GPIO amp control, persistent `volume.vConfig` storage, WAV/MP3 decoders.
- **JOY**: Gamepad input polling.
- **TESTS**: Hardware test examples (`Test1-GE-Carousel`, `Test2-Audio-Card`).

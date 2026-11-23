# Vendored: SensorLib (MIT, (c) 2022 lewis he)

* Source: LilyGO `T-Display-S3-AMOLED-1.43-1.75` repository, `libraries/SensorLib-20240907/`
  (checkout `87aabe888eea6a7c0f95ce1991ca75fa98c2a172`). Reports version 0.2.0.
* Why vendored: the PlatformIO registry `lewisxhe/SensorLib @ 0.2.0` has no
  `TouchDrvCST92xx.h` (PLAN.md §2); this snapshot does.
* Copied **unmodified**: `src/`, `LICENSE`, `library.json`, `library.properties`, `README.md`.
  Not copied (not needed to build, ~24 MB): `datasheet/`, `examples/`, `tools/`, `CMakeLists.txt`,
  `Kconfig`, `platformio.ini`, `keywords.txt`.
* Used: `TouchDrvCST92xx` (touch). Everything else is unused and dropped by the linker.

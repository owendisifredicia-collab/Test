# Engine Debug (AML)

Mod percobaan pertama untuk GTA San Andreas Android menggunakan Android Mod Loader.

## Fitur
- Memastikan plugin berhasil dimuat oleh AML.
- Memeriksa keberadaan `libGTASA.so`.
- Menulis status inisialisasi ke log Android dengan tag `EngineDebug`.
- Build otomatis untuk ARM32 (`armeabi-v7a`) dan ARM64 (`arm64-v8a`).

## Build
Setiap push ke branch `main` menjalankan GitHub Actions. Workflow manual juga tersedia melalui tab **Actions**.

File hasil build tersedia sebagai artifact bernama **EngineDebug-AML**.

Catatan: plugin ini adalah tes pemuatan dan logging. Belum mengubah gameplay.

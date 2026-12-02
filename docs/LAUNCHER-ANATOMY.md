# Anatomi Launcher ala RavenXior (FoMT/AWL) — dan Rencana Launcher Kita
Disusun 2026-12-02 dari bedah dex + JNI + changelog kedua APK. Tujuan user: belajar runtime supaya bisa bikin launcher kayak FoMT dulu.

## Proses & layar (dari manifest + kelas Java, identik di kedua game)
- **AwlApp/FomtApp (Application)**: kode pertama yang jalan; memasang crash handler global SEBELUM activity apa pun (launcher yang mati sebelum onCreate tetap meninggalkan launcher_crash.txt).
- **Launcher** (MAIN, proses utama): layar utama + semua tab pengaturan + tombol Play. Tab: **Game, Tampilan, Kontrol, Touch screen, Mods, Lanjutan, Debug, RAM**.
- **ImportActivity** (proses **:import** terpisah): pilih file game .nsp/.xci, prod.keys, update .nsp opsional, DLC multi-file; mode **Load** (dibaca dari file tiap start) atau **Unpack** (ditulis ke folder data). Proses terpisah supaya impor berat/ngadat tidak menjatuhkan launcher.
- **GameActivity** (proses **:game**, NativeActivity, hardwareAccelerated=false): memuat lib<game>.so lewat meta-data lib_name; Java-nya tipis, semua kerja di native.
- **ControlsEditor**: editor tata letak gamepad layar (semua tombol bisa dipindah, termasuk tombol "!" bug-mark).
- **RelaunchActivity** (proses **:relaunch**, excludeFromRecents): jembatan restart bersih (ganti config/update tanpa sisa proses game).
- **LogProvider** (content provider): membagikan log lewat share sheet.

## Kontrak Java ↔ native (JNI GameActivity, sama di dua game)
nativeCheatBuildId/Count/Enabled/Kind/Name/Path/Set (cheat dibaca native, Java cuma menampilkan), nativeFrames (statistik frame), nativeMenuOpen, nativePaused/nativeSetPaused. AWL (runtime lebih baru) menambah nativeLog + nativeSurface. Pola: **Java tidak tahu apa-apa soal game**; ia bertanya dan memerintah lewat belasan fungsi ini saja.

## Kontrak file di folder data ("SOS FoMT" / "SOS AWL") — jantung desainnya
Launcher dan runtime TIDAK berbagi memori; mereka berbagi **file teks kecil**:
- `config.txt` — semua pengaturan sebagai `NX_*=nilai`; ditulis launcher, dibaca runtime saat Play. Config ketik-tangan user menang (dijaga `launcher_last.txt`).
- `nx.log` + `nx.log.prev` — log runtime sesi ini & sebelumnya; ekspor log menggabungkan SUMMARY + keduanya (+ exit_info, crash) jadi satu `Download/fomt-log.txt` yang bisa di-upload (form-data ke webhook Discord) atau dibagikan.
- `spirv/import.txt` — penanda langkah **Prepare (once)**: setelah impor, Play pertama menyiapkan shader (terjemahan SPIR-V + shader mods, beberapa detik); kalau file ini hilang, Prepare dianggap belum selesai.
- File belajar-sendiri per perangkat (runtime mengingat solusi yang berhasil di HP itu): `swapchain_level.txt` (cara membuat surface yang tidak ditolak driver), `window_simple.txt` (tangga jendela sederhana setelah black-screen 8 detik, kasus Poco F5), `gpu_hang_skip.txt` (daftar shader yang bikin GPU mati → dilewati sejak start berikutnya).
- `extract/` — hasil Unpack (romfs, dlc0, dlc1, …); `cheat.txt` format Atmosphere ditaruh user di folder yang ditunjukkan app; folder `mods/<Nama>/` (romfs/exefs/exefs_patches).
- `exit_info.txt` (Android 11+: alasan sistem membunuh proses + PSS/RSS), `launcher_crash.txt` (di folder data + folder app + Download/SOS …).

## Alur hidup satu sesi
1. Launcher dibuka → cek update (GitHub API + pengumuman webhook Discord) → user atur tab → semua jadi config.txt.
2. Belum ada game? ImportActivity (:import) → importer native mendekripsi & memverifikasi build → folder data terisi (atau mode Load mencatat file sumber).
3. Play pertama → **Prepare** (:game, menyiapkan shader, ditandai spirv/import.txt).
4. Play → GameActivity (:game) → runtime memuat NSO, menjawab SVC/HLE, menggambar via Vulkan; launcher tidak ikut campur.
5. Crash/hang → log & crash file sudah di disk; user Export log dari launcher; developer membaca dari jarak jauh. Butuh restart bersih → RelaunchActivity.

## Pelajaran desain yang ditiru (untuk launcher kita)
1. Pisahkan proses: UI, impor, game — crash satu tidak menyeret lainnya, dan log tetap bisa diekspor walau game tak bisa dibuka.
2. Kontrak antar-bagian = file teks kecil yang bisa dibaca manusia, bukan database: gampang di-debug dari log tester, gampang diedit tangan.
3. Launcher menulis config, runtime membaca — satu arah, tanpa IPC rumit.
4. Siapkan langkah Prepare sekali jalan untuk kerja berat pertama (shader), dengan file penanda.
5. Runtime boleh "belajar" per perangkat lewat file state kecil dengan tombol Reset.
6. Java setipis mungkin; kontrak JNI belasan fungsi; semua kecerdasan di native.
7. Log adalah fitur utama, bukan tempelan: handler sejak Application, ekspor satu file, format SUMMARY.

## Rencana bangun launcher kita (anak tangga, pola GitHub seperti proyek user lain)
- **S1 Kerangka**: app Android (Java) dengan Application+crash handler, Launcher bertab kosong, tiga proses (:import, :game, :relaunch) di manifest, folder data "SOS Village" (nama kerja), ekspor log kosong. Bukti: APK terinstall, tab bisa dibuka, crash handler menulis file.
- **S2 Config**: tab Game/Tampilan/RAM menulis & membaca config.txt NX_*; aturan config-tangan-menang via launcher_last.txt. Bukti: edit tangan tidak tertimpa launcher.
- **S3 Impor (kerangka)**: pemilih file .nsp/.xci + prod.keys, mode Load/Unpack sebagai pilihan UI; verifikasi ExeFS dari dump yang SUDAH terdekripsi (kasus Village kita: exefs/main + build ID 4c36bd67… sebagai "build yang dikenal"). Bukti: dump Village dikenali, dump lain ditolak dengan pesan jelas.
- **S4 Play + Prepare**: GameActivity NativeActivity memuat lib runtime kerangka kita (baru menggambar layar diagnosa + menulis nx.log), langkah Prepare dengan penanda spirv/import.txt. Bukti: alur Import → Prepare → Play jalan ujung-ke-ujung dengan runtime boneka.
- **S5** baru isi runtime beneran (loader NSO dst, tangga blueprint AWL).
Setiap S = branch + PR kecil seperti biasa; build via GitHub Actions (user tanpa PC), tes di HP user.

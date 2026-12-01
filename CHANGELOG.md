# Changelog Deskmon

Catatan perubahan fitur **Deskmon**ke versi **v2.0.1.1**.

---

## [2.0.1.1] — Pembaruan Utama

### Tampilan & Kenyamanan Pengguna
- **Tampilan Baru yang Lebih Modern & Rapi**
  - Desain antarmuka diperbarui menyeluruh agar lebih bersih, responsif, dan nyaman dipandang di Windows, macOS, dan Linux.
  - Perbaikan tampilan *title bar* dan tombol kontrol jendela pada macOS agar tidak saling bertumpuk.
  - Perbaikan kolom input dan kotak catatan (*Need Review* & detail tugas) agar teks petunjuk (*placeholder*) langsung menghilang saat mulai mengetik dan tidak bertabrakan dengan tulisan.

### Pembaruan Aplikasi Otomatis (*Auto-Update*)
- **Cek Pembaruan Otomatis Setiap 3 Menit**
  - Aplikasi secara otomatis memeriksa ketersediaan versi terbaru saat dibuka, saat masuk akun, dan secara berkala setiap 3 menit tanpa mengganggu pekerjaan.
- **Unduhan di Latar Belakang & Tombol Restart**
  - Tombol **Periksa Pembaruan** kini berada di dalam menu dropdown **Pengaturan**.
  - Tombol pembaruan di bagian atas aplikasi hanya muncul saat pembaruan benar-benar sedang diunduh (lengkap dengan indikator proses dan persentase) dan saat pembaruan sudah siap — tinggal klik **Restart Aplikasi** untuk langsung memperbarui.
  - Mendukung pembaruan langsung untuk pengguna **Windows**, **macOS**, dan **Linux**.

### Kontrol Jendela, Keamanan & Performa
- **Pilihan Tutup Aplikasi atau Tetap Berjalan di Latar Belakang**
  - Saat menekan tombol tutup jendela (`×`), kini muncul pop-up konfirmasi untuk memilih **Keluar** dari aplikasi sepenuhnya atau membiarkannya tetap berjalan di **System Tray** (Windows/Linux) / **Menu Bar** (macOS).
  - Pilihan keluar tetap menjaga alur pencatatan tugas aktif dan alasan pulang lebih awal seperti semestinya.
- **Verifikasi Jaringan Kantor Saat Login**
  - Penambahan verifikasi jaringan perangkat secara otomatis saat masuk akun serta pesan informasi yang lebih jelas apabila login ditolak oleh aturan jaringan atau alamat IP server.

### Installer Resmi Multi-OS
- **Paket Pemasangan Lengkap untuk Semua OS**
  - **Windows**: Installer `.exe` baru dengan tampilan modern serta opsi mempertahankan atau menghapus data saat mencopot pemasangan.
  - **macOS**: Paket `.dmg` lengkap beserta alat bantu *uninstall*.
  - **Linux**: Paket installer `.deb` untuk Debian/Ubuntu serta paket portabel.

---
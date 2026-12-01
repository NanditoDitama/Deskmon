#!/usr/bin/env python3
"""
Deskmon Interactive Documentation Generator
=========================================
Memindai source C++ (.h/.cpp) dan QML (.qml) berdasarkan CMakeLists.txt
untuk menghasilkan docs/docs-data.js secara akurat dan bebas ketergantungan eksternal.

Jalankan:
    python scripts/generate_docs.py
"""

from __future__ import annotations

import json
import re
from datetime import datetime
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CMAKE_FILE = ROOT / "CMakeLists.txt"
VERSION_FILE = ROOT / "version.txt"
DOCS_DIR = ROOT / "docs"
OUTPUT_JS = DOCS_DIR / "docs-data.js"


# Penjelasan ringkas kurasi Bahasa Indonesia untuk tiap objek C++ & QML aktif
DESCRIPTIONS: dict[str, dict] = {
    # --- C++ App & Services ---
    "AppController": {
        "summary": "Fasad (facade) utama aplikasi yang menghubungkan seluruh layanan C++ (Auth, Task, WorkTime, Tracking, Updater, Database) ke QML melalui context property global `logger`.",
        "role": "Mengelola siklus hidup repositori dan service, meneruskan properti reaktif (`Q_PROPERTY`) serta aksi UI (`Q_INVOKABLE`) dari QML ke modul fitur masing-masing.",
        "usage": "// Di main.cpp\nAppController logger;\nengine.rootContext()->setContextProperty(\"logger\", &logger);\n\n// Di QML\nlogger.authenticate(username, password)\nlogger.checkForUpdates()",
    },
    "AuthManager": {
        "summary": "Mengelola autentikasi pengguna (`/login`, `/logout`), penyimpanan token & profil lokal, auto-login, serta pembacaan alamat MAC default gateway lintas OS.",
        "role": "Mengirim kredensial dan array `gateway_macs` saat login, menyimpan user aktif ke `UserRepository`, memancarkan sinyal `showAuthTokenErrorWindow` bila sesi 401 kedaluwarsa, dan mengurutkan proses logout dengan aman.",
        "usage": "QString err = m_authManager->authenticate(\"user@pranala.co.id\", \"secret\");\nQStringList macs = AuthManager::collectGatewayMacs();",
    },
    "TaskManager": {
        "summary": "Mengatur siklus hidup task pengguna: sinkronisasi task dari server, aktivasi dengan jeda aman 2 detik, pause/resume, ping berkala, pengajuan Need Review, serta pengiriman detail pekerjaan.",
        "role": "Menjaga konsistensi timer task aktif, memproses sinkronisasi daftar task di background thread (`QThreadPool`), dan menangani antrean fallback offline saat pengajuan *Need Review* gagal.",
        "usage": "m_taskManager->setActiveTask(taskId);\nm_taskManager->toggleTaskPause();\nm_taskManager->submitNeedReview(taskId, \"Need verification\");",
    },
    "WorkTimeTracker": {
        "summary": "Melacak durasi kerja harian (*Time At Work*) dengan target 9 jam (32.400 detik), sinkronisasi ke backend, serta pengajuan alasan pulang lebih awal (*Early Leave*).",
        "role": "Menyimpan progres waktu kerja harian per tanggal ke `WorkTimeRepository`, mereset hitungan saat pergantian hari, dan memvalidasi alasan pulang awal sebelum aplikasi keluar.",
        "usage": "m_workTimeTracker->checkAndCreateNewDayRecord();\nm_workTimeTracker->submitEarlyLeaveReason(\"Izin keperluan keluarga\");",
    },
    "ActivityTracker": {
        "summary": "Merekam aplikasi aktif, judul jendela, dan domain situs web yang sedang digunakan pengguna secara real-time, lalu menyimpannya ke `WorkLogRepository`.",
        "role": "Menggunakan `WindowInfoProvider` di worker thread agar polling tidak membekukan UI, mendaftarkan lokasi executable ikon ke `AppIconProvider`, dan mencatat rentang waktu *Idle*.",
        "usage": "m_activityTracker->logActiveWindow(m_taskManager->isTaskPaused());",
    },
    "IdleChecker": {
        "summary": "Mendeteksi kondisi tidak aktif (*idle*) dari input mouse/keyboard lintas OS (Windows, macOS Cocoa/IOKit, Linux X11), lalu menjeda task aktif secara otomatis.",
        "role": "Memonitor waktu idle sistem setiap detik, memancarkan notifikasi ketika ambang batas tercapai (`idleThreshold`), mencatat durasi idle saat pengguna kembali aktif, serta menampilkan/menutup `IdleNotificationWindow`.",
        "usage": "IdleChecker idleChecker(&logger);\nidleChecker.setIdleThreshold(180);",
    },
    "ProductivityStatsService": {
        "summary": "Menghitung statistik waktu *Productive*, *Non-Productive*, *Idle*, dan *Neutral* serta mengirim laporan penggunaan aplikasi harian (`/productivity-app`) dan detik produktif ke API.",
        "role": "Menggabungkan data log aktivitas (`WorkLogRepository`) dengan klasifikasi aplikasi/domain (`ProductivityAppRepository`) untuk tampilan grafik dashboard dan sinkronisasi backend.",
        "usage": "QVariantMap stats = m_prodStatsService->productivityStats(startDate, endDate);",
    },
    "UpdateManager": {
        "summary": "Mesin *auto-updater* lintas OS yang memeriksa manifest `version.json`, mengecek pembaruan berkala tiap 3 menit, mengunduh arsip update, memverifikasi SHA-256, mengekstrak staging, dan menjalankan skrip penggantian biner saat restart/keluar.",
        "role": "Menjalankan alur non-blocking (`idle` -> `checking` -> `downloading` -> `verifying` -> `extracting` -> `ready`), mendukung `tar.gz` (Linux) & `.zip` (Windows/macOS), serta membersihkan staging versi lama saat startup.",
        "usage": "m_updateManager->checkForUpdates(true);\nm_updateManager->startPeriodicCheck(180000);\nm_updateManager->armRestartToUpdate();",
    },
    # --- Core Database ---
    "DatabaseManager": {
        "summary": "Singleton pengelola koneksi SQLite `deskmon.db`, inisialisasi skema tabel, view `aplikasi`, indeks performa, transaksi database, dan migrasi dari versi lama.",
        "role": "Menyediakan akses terpusat ke instance `QSqlDatabase`, memastikan PRAGMA `foreign_keys = ON` dan `busy_timeout`, serta memigrasikan database v1 legacy secara aman.",
        "usage": "DatabaseManager::instance().initialize();\nQSqlDatabase db = DatabaseManager::instance().database();",
    },
    "UserRepository": {
        "summary": "Repository SQLite untuk data akun pengguna, token autentikasi tersimpan, email login terakhir (`last_login_email`), departemen/role, dan profil lokal.",
        "role": "Menangani operasi baca/tulis tabel `users` dan `app_preferences` untuk mendukung `AuthManager`.",
    },
    "TaskRepository": {
        "summary": "Repository SQLite untuk tabel `tasks`, `task_pause_logs`, dan arsip riwayat task (`completed_tasks`), termasuk sinkronisasi massal dan kalkulasi status kedaluwarsa task bulan sebelumnya.",
        "role": "Menyediakan model daftar task untuk QML (`getTasksForUser`), melacak task aktif/jeda saat startup, dan menghitung jumlah task pending yang sudah mulai berjalan.",
    },
    "WorkTimeRepository": {
        "summary": "Repository SQLite untuk tabel `work_time` yang menyimpan akumulasi detik kerja pengguna per tanggal (`YYYY-MM-DD`).",
        "role": "Memastikan progres *Time At Work* bertahan meskipun aplikasi ditutup atau berpindah hari.",
    },
    "WorkLogRepository": {
        "summary": "Repository SQLite untuk tabel `work_logs` yang merekam segmen jendela aktif dan idle, disertai cache hitungan, filter rentang tanggal, dan `QSqlQueryModel` untuk Activity Monitor.",
        "role": "Mengoptimalkan query ringkasan hari ini dan rentang tanggal tertentu melalui indeks terstruktur serta cache invalidation otomatis.",
    },
    "ProductivityAppRepository": {
        "summary": "Repository SQLite untuk tabel aplikasi produktif/non-produktif (`applications`, `productivity_apps`, view `aplikasi`) dan pengaturan `idle_threshold`.",
        "role": "Menyediakan dua `QSqlQueryModel` untuk tabel aplikasi pantauan serta cache lookup cepat (`appName` & domain) untuk `ProductivityStatsService`.",
    },
    # --- Core Network & Platform ---
    "ApiClient": {
        "summary": "Pembungkus `QNetworkAccessManager` untuk permintaan HTTP `GET`, `POST`, dan `PUT` dengan penyisipan otomatis header `Authorization: Bearer <token>` dan override `DESKMON_API_BASE_URL`.",
        "role": "Menstandarkan komunikasi REST API ke `https://deskmon.pranala-dt.co.id/api` (atau server uji lokal dalam unit test).",
    },
    "WindowInfoProvider": {
        "summary": "Abstraksi lintas OS untuk membaca aplikasi fokus saat ini, judul jendela, lokasi executable, serta mengekstrak/memvalidasi domain situs web pada browser (`isValidWebHost`).",
        "role": "Memiliki implementasi terpisah untuk Windows (`WindowInfoProvider_Win.cpp`), macOS (`WindowInfoProvider_Mac.cpp`, termasuk `configureMacWindowTitleBar`), dan Linux (`WindowInfoProvider_Linux.cpp`).",
    },
    "AppIconProvider": {
        "summary": "Image provider QML asinkron (`image://appicon/...`) yang mengekstrak ikon aplikasi dari sistem OS atau mengunduh favicon domain web dengan cache lokal di background thread.",
        "role": "Menampilkan badge ikon aplikasi dan website di `ActivityMonitorView` dan `ProductivityView` tanpa menghambat frame rate UI.",
    },
    "ThemedIconProvider": {
        "summary": "Image provider QML (`image://icon/...`) yang merender aset vektor SVG beresolusi HiDPI dan mewarnainya secara dinamis sesuai parameter query `?color=#hex`.",
        "role": "Memungkinkan seluruh ikon SVG beradaptasi otomatis terhadap `Theme.textColor` maupun `Theme.primaryColor` saat berganti Light/Dark Mode.",
    },
    # --- QML Singletons & Root ---
    "Theme": {
        "summary": "Singleton QML penyedia seluruh token warna (Light/Dark Mode), ukuran font, radius sudut, kontrol tinggi, dan utilitas transparansi (`alpha`).",
        "role": "Menyimpan preferensi tema pengguna secara persisten via `QtCore.Settings` (`isDarkMode`, `hasCustomTheme`) dan memicu animasi transisi tema.",
    },
    "Lang": {
        "summary": "Singleton QML kamus multi-bahasa (`en` dan `id`) dengan fungsi lookup `Lang.t(key)` dan penyimpanan pilihan bahasa persisten.",
        "role": "Awalnya mendeteksi bahasa sistem perangkat bila belum dikustomisasi, lalu mempertahankan pilihan pengguna lewat `hasCustomLanguage` (`QtCore.Settings`). Disinkronkan saat build oleh `scripts/sync_i18n.py`.",
    },
    "Main": {
        "summary": "Root `ApplicationWindow` / `Window` Deskmon yang mengatur perpindahan Login vs Dashboard, seluruh dialog global modal, notifikasi toast, resize frameless window, dan konfirmasi tutup aplikasi.",
        "role": "Mendengarkan sinyal `AppController` untuk menampilkan popup detail task, ping error, sesi berakhir (401), pembaruan aplikasi, dan `CloseConfirmDialog`.",
    },
    # --- QML Layouts & Pages ---
    "HeaderLayout": {
        "summary": "Bilah atas aplikasi yang menampilkan logo & versi Deskmon, nama pengguna di tengah, menu dropdown Settings (Mode, Bahasa, Check Update, Logout), Refresh, tombol status download/restart update, tautan website, dan kontrol jendela.",
        "role": "Menyesuaikan margin kiri otomatis untuk tombol native macOS (*traffic lights*) dan menyembunyikan tombol update header saat status `idle`/`checking`/`error`.",
        "usage": "HeaderLayout {\n    username: logger.currentUserName\n    onRefreshClicked: logger.syncTasks()\n    onLogoutClicked: logger.logout()\n}",
    },
    "BodyLayout": {
        "summary": "Tata letak isi utama Dashboard yang mengoordinasikan panel `ProductivityView`, `CurrentTaskView`, dan `ActivityMonitorView` secara responsif.",
        "role": "Menyusun grid kartu dan meneruskan aksi task/review/filter dari sub-view ke `DashboardPage`.",
        "usage": "BodyLayout {\n    Layout.fillWidth: true\n    Layout.fillHeight: true\n}",
    },
    "LoginPage": {
        "summary": "Halaman masuk akun dengan input username/email, password (*show/hide toggle*), indikator loading, tampilan error verifikasi IP/MAC dari server, serta kontrol jendela terintegrasi.",
        "role": "Memvalidasi input sebelum memanggil `logger.authenticate(...)` dan beralih ke `DashboardPage` saat login sukses.",
    },
    "DashboardPage": {
        "summary": "Kontainer halaman utama setelah login yang menggabungkan `HeaderLayout` dan `BodyLayout` serta meneruskan sinyal `logoutRequested` dan `needReviewRequested`.",
        "role": "Menjadi titik temu navigasi utama dashboard pemantauan kerja.",
    },
    "ProductivityView": {
        "summary": "Panel statistik produktivitas harian yang menampilkan total waktu *Productive*, *Non-Productive*, *Neutral*, dan *Idle* serta tombol akses aplikasi terpantau.",
        "role": "Mengambil data `logger.productivityStats` dan membuka dialog pengajuan/daftar aplikasi.",
    },
    "CurrentTaskView": {
        "summary": "Panel daftar task pengguna, status tiap task (*Is Running*, *Paused*, *Pending*, *Need Review*, *Need Revise*), kontrol play/pause/finish, dan pengajuan *Need Review*.",
        "role": "Menampilkan dialog konfirmasi saat berpindah task aktif dan menjaga status loading task yang menunggu konfirmasi *Need Review*.",
    },
    "ActivityMonitorView": {
        "summary": "Panel pemantau jendela aktif saat ini (*Current Window*) beserta riwayat log aplikasi/website yang dapat difilter berdasarkan rentang tanggal.",
        "role": "Menampilkan ikon aplikasi via `AppIconBadge`, status idle, dan model log `logger.logModel`.",
    },
    "DateRangeDialog": {
        "summary": "Dialog pemilih rentang tanggal (*Quick Select* atau tanggal kustom) untuk menyaring data log aktivitas dan statistik produktivitas.",
        "role": "Memanggil `logger.setLogFilter(start, end)` atau `logger.clearLogFilter()` sesuai pilihan pengguna.",
    },
    # --- QML Application Submission ---
    "MonitoredApplicationsDialog": {
        "summary": "Dialog daftar seluruh aplikasi dan situs web yang terdaftar sebagai *Productive* atau *Non-Productive*.",
        "role": "Menampilkan model `logger.productiveAppsModel` & `logger.nonProductiveAppsModel` beserta pencarian cepat.",
    },
    "AddApplicationRequestDialog": {
        "summary": "Dialog formulir pengajuan aplikasi atau domain situs web baru agar masuk daftar pemantauan produktivitas.",
        "role": "Mengirim pengajuan lewat `logger.addProductivityApp(...)` dengan validasi nama aplikasi/domain.",
    },
    "PendingAppRequestsDialog": {
        "summary": "Dialog untuk meninjau daftar pengajuan aplikasi/domain yang masih berstatus tertunda (*Pending*).",
        "role": "Memuat daftar via `logger.getPendingApplicationRequests()`.",
    },
    # --- QML Reusable Components ---
    "CustomButton": {
        "summary": "Tombol kustom reusable berbasis `Templates.Button` dengan dukungan warna latar, hover, border, radius, dan ikon opsional konsisten terhadap `Theme`.",
        "usage": "CustomButton {\n    text: Lang.t(\"Save\")\n    btnColor: Theme.primaryColor\n    btnHoverColor: Theme.primaryHoverColor\n    onClicked: submitForm()\n}",
    },
    "CustomCard": {
        "summary": "Kartu kontainer reusable dengan warna latar (`Theme.cardColor`), border halus (`Theme.dividerColor`), dan sudut membulat standar Deskmon.",
        "usage": "CustomCard {\n    Layout.fillWidth: true\n    cardRadius: Theme.radiusMedium\n    // isi konten kartu\n}",
    },
    "CustomDialog": {
        "summary": "Template dialog modal dasar dengan header, tombol tutup, dan area konten terstandar.",
    },
    "CustomTextField": {
        "summary": "Kolom input teks kustom berbasis `Templates.TextField` dengan ikon kiri opsional, warna fokus aktif (`Theme.primaryColor`), dan *placeholder* otomatis.",
        "usage": "CustomTextField {\n    placeholderText: Lang.t(\"Email or username\")\n    leftIconSource: \"image://icon/user.svg?\" + Theme.mutedTextColor\n}",
    },
    "CustomToolTip": {
        "summary": "Tooltip melayang ringan yang mengikuti tema Light/Dark untuk tombol ikon di header dan toolbar.",
    },
    "CustomScrollBar": {
        "summary": "ScrollBar minimalis yang menyatu dengan tema aplikasi untuk daftar task dan kotak teks.",
    },
    "AppIconBadge": {
        "summary": "Komponen badge ikon yang menampilkan ikon aplikasi atau favicon domain web dari `AppIconProvider` dengan fallback huruf/ikon default.",
    },
    "LiquidThemeOverlay": {
        "summary": "Efek animasi transisi visual halus (*liquid reveal*) saat pengguna mengganti mode Terang <-> Gelap.",
    },
    "StatusBadge": {
        "summary": "Badge pil status berwarna otomatis (`On-Progress`, `Review`, `Paused`, `Need Revise`, `Pending`) mengikuti palet `Theme`.",
        "usage": "StatusBadge {\n    status: \"On-Progress\" // atau \"Review\", \"Paused\", \"Need Revise\", \"Pending\"\n}",
    },
    "WorkTimerCard": {
        "summary": "Kartu tampilan pengatur waktu kerja harian (*Time At Work*) beserta progres terhadap target durasi kerja serta jam Clock In/Out.",
        "usage": "WorkTimerCard {\n    clockIn: \"08:30\"\n    clockOut: \"17:30\"\n}",
    },
    "WindowControls": {
        "summary": "Tombol kontrol jendela frameless (Minimize, Maximize/Restore, Close) khusus Windows & Linux (`visible: Qt.platform.os !== 'osx'`).",
        "usage": "WindowControls {\n    // Otomatis tersembunyi di macOS (Qt.platform.os === \"osx\")\n}",
    },
    "ToastNotification": {
        "summary": "Komponen notifikasi toast non-blocking (`success`, `info`, `warning`, `error`) dengan tombol aksi opsional seperti *View Details*.",
        "usage": "toast.show(\"Update downloaded\", \"Restart Application\", function() {\n    logger.restartToApplyUpdate()\n}, \"success\", 5000)",
    },
    # --- QML Dialogs ---
    "CloseConfirmDialog": {
        "summary": "Dialog konfirmasi saat menekan tombol tutup jendela (`×`): memilih **Quit** atau tetap berjalan di **System Tray** (Windows/Linux) / **Menu Bar** (macOS).",
        "role": "Memancarkan sinyal `quitRequested()` untuk menjalankan alur keluar `quitApplication`, atau `minimizeToTrayRequested()` untuk `window.hide()`.",
        "usage": "CloseConfirmDialog {\n    id: closeConfirmDialog\n    onMinimizeToTrayRequested: window.hide()\n    onQuitRequested: logger.requestApplicationQuit()\n}",
    },
    "UpdateDialog": {
        "summary": "Dialog informasi pembaruan untuk melihat catatan rilis, progres unduhan, detail error pembaruan, aksi **Retry Update**, tautan halaman rilis manual, atau **Restart Application**.",
        "usage": "UpdateDialog {\n    currentVersion: Qt.application.version\n    updateState: logger.updateState\n    updateProgress: logger.updateProgress\n    onRestartRequested: logger.restartToApplyUpdate()\n}",
    },
    "ConfirmSwitchDialog": {
        "summary": "Dialog konfirmasi ketika pengguna hendak beralih ke task lain saat ada task aktif yang berjalan.",
    },
    "TaskDetailsDialog": {
        "summary": "Dialog pengisian catatan/detail pekerjaan saat menghentikan, mengganti, atau keluar dari task aktif.",
    },
    "TaskDetailPopup": {
        "summary": "Popup ringkas untuk melihat deskripsi lengkap sebuah task.",
    },
    "NeedReviewDialog": {
        "summary": "Dialog pengajuan status *Need Review* pada task dengan input alasan wajib (maksimal 500 karakter).",
    },
    "EarlyLeaveDialog": {
        "summary": "Dialog pengisian alasan pulang lebih awal ketika total jam kerja harian belum mencapai target 9 jam saat pengguna memilih keluar.",
    },
    "TimeUpPopup": {
        "summary": "Popup peringatan ketika waktu kerja suatu task telah melewati batas durasi maksimal yang dialokasikan.",
    },
    "IdleNotificationWindow": {
        "summary": "Jendela pengingat mengambang yang muncul saat sistem mendeteksi pengguna kembali aktif setelah periode *idle*.",
    },
    "AuthErrorWindow": {
        "summary": "Jendela pemberitahuan ketika token sesi autentikasi kedaluwarsa (HTTP 401) untuk mengarahkan pengguna login kembali.",
    },
    "PingErrorDialog": {
        "summary": "Dialog peringatan non-destruktif saat koneksi ke server ping gagal atau terputus sementara.",
    },
    "FailureDialog": {
        "summary": "Dialog pesan kesalahan umum untuk menampilkan detail kegagalan aksi ke pengguna.",
    },
}

CATEGORY_META = [
    ("cpp-app", "C++ App & Services", "Orkestrator utama dan fitur logika bisnis inti di `src/app/` dan `src/features/`."),
    ("cpp-db", "Database & Repositories", "Manajemen SQLite terpusat dan repository tabel di `src/core/database/`."),
    ("cpp-platform", "Platform & Network", "Klien REST API, pembaca jendela aktif OS, dan image provider di `src/core/`."),
    ("qml-singletons", "QML Singletons & Root", "Tema persisten, kamus multi-bahasa, dan root jendela aplikasi."),
    ("qml-layouts", "QML Layouts & Views", "Tata letak header/body, halaman Login, dan panel Dashboard."),
    ("qml-appsub", "QML App Submission", "Dialog daftar dan pengajuan aplikasi/domain pantauan."),
    ("qml-components", "QML UI Components", "Komponen UI reusable yang membentuk antarmuka Deskmon."),
    ("qml-dialogs", "QML Global Dialogs", "Dialog konfirmasi, pembaruan, pengingat idle, dan error."),
    ("data-api", "Database & REST API", "Daftar tabel SQLite `deskmon.db` dan endpoint backend HTTP yang digunakan klien."),
]

SKIP_TYPES = {
    "int", "bool", "void", "qreal", "qint64", "quint64", "quint32", "double", "float",
    "QString", "QStringList", "QVariant", "QVariantMap", "QVariantList", "QByteArray",
    "QJsonObject", "QJsonArray", "QUrl", "QDate", "QDateTime", "QSize", "QPixmap",
    "QSqlDatabase", "QSqlQueryModel", "QAbstractItemModel", "QNetworkReply",
    "QNetworkAccessManager", "QNetworkRequest", "QObject", "QTimer", "QWindow",
    "QSet", "QHash", "QMap", "QPair", "QList", "QVector", "QPointer",
    "string", "var", "real", "color", "Item", "Rectangle", "Dialog", "Window",
    "ApplicationWindow", "QtObject", "Button", "Label", "Text", "Menu", "MenuItem",
}


def parse_cmake_lists():
    text = CMAKE_FILE.read_text(encoding="utf-8")
    core_headers = re.findall(r"(src/[^\s\)]+\.h)", text)
    qml_files = re.findall(r"(qml/[^\s\)]+\.qml)", text)
    # Remove duplicates while preserving order
    return list(dict.fromkeys(core_headers)), list(dict.fromkeys(qml_files))


def extract_type_refs(sig: str, all_names: set[str], self_name: str) -> list[str]:
    tokens = re.findall(r"\b([A-Z][A-Za-z0-9_]+)\b", sig)
    refs = []
    for tok in tokens:
        if tok in all_names and tok != self_name and tok not in refs:
            refs.append(tok)
    return refs


def parse_cpp_header(rel_path: str, all_names: set[str]) -> dict:
    path = ROOT / rel_path
    text = path.read_text(encoding="utf-8", errors="replace")

    class_match = re.search(r"^\s*class\s+(\w+)\s*(?::\s*public\s+([A-Za-z0-9_:<>\*]+))?\s*(?:\n\s*)?\{", text, re.MULTILINE)
    name = class_match.group(1) if class_match else path.stem
    base_class = class_match.group(2) if class_match and class_match.group(2) else ""

    props = []
    for pm in re.finditer(r"Q_PROPERTY\(([^)]+)\)", text):
        raw = " ".join(pm.group(1).split())
        tokens = raw.split()
        if len(tokens) >= 2:
            ptype = tokens[0]
            pname = tokens[1]
            notify_m = re.search(r"NOTIFY\s+(\w+)", raw)
            props.append({
                "name": pname,
                "type": ptype,
                "signature": f"Q_PROPERTY({raw})",
                "notify": notify_m.group(1) if notify_m else "",
            })

    methods = []
    signals = []
    enums = []

    for em in re.finditer(r"enum\s+(?:class\s+)?(\w+)\s*\{([^}]+)\}", text):
        vals = [v.strip().split("=")[0].strip() for v in em.group(2).split(",") if v.strip()]
        enums.append({"name": em.group(1), "values": vals})

    section = "private"
    brace_depth = 0
    in_class = False
    for line in text.splitlines():
        stripped = line.strip()
        if not in_class:
            if re.search(rf"\bclass\s+{re.escape(name)}\b", stripped):
                in_class = True
        if not in_class:
            continue

        brace_depth += stripped.count("{") - stripped.count("}")
        if stripped.startswith("public slots:"):
            section = "public slots"
            continue
        elif stripped.startswith("public:"):
            section = "public"
            continue
        elif stripped.startswith("signals:"):
            section = "signals"
            continue
        elif stripped.startswith("protected:") or stripped.startswith("private:") or stripped.startswith("private slots:"):
            section = "private"
            continue

        if section not in ("public", "public slots", "signals"):
            continue
        if stripped.startswith("//") or stripped.startswith("/*") or stripped.startswith("*") or stripped.startswith("using ") or stripped.startswith("struct "):
            continue
        if stripped.startswith(("Q_OBJECT", "Q_ENUM", "Q_PROPERTY", "Q_DECLARE_", "Q_FLAG")):
            continue
        if "(" not in stripped or stripped.startswith("~") or stripped.startswith(f"explicit {name}") or stripped.startswith(f"{name}("):
            continue

        clean_sig = re.sub(r"\s*\{.*", "", stripped).rstrip(";").strip()
        is_invokable = "Q_INVOKABLE" in clean_sig
        clean_sig_no_macro = clean_sig.replace("Q_INVOKABLE ", "").strip()
        m = re.match(r"^(?:static\s+|virtual\s+|inline\s+)*([\w:<>\s\*&]+?)\s+(\w+)\s*\(([^)]*)\)", clean_sig_no_macro)
        if not m:
            continue
        ret_type = m.group(1).strip()
        fn_name = m.group(2).strip()
        params = " ".join(m.group(3).split())
        entry = {
            "name": fn_name,
            "returnType": ret_type,
            "params": params,
            "signature": clean_sig,
            "invokable": is_invokable,
            "static": "static " in clean_sig,
            "slot": section == "public slots",
        }
        if section == "signals":
            signals.append(entry)
        else:
            methods.append(entry)

    # Depends on (types referenced in header members/includes)
    include_refs = []
    for inc in re.findall(r'#include\s+"([^"]+)"', text):
        stem = Path(inc).stem
        if stem in all_names and stem != name and stem not in include_refs:
            include_refs.append(stem)

    all_sigs = " ".join([m["signature"] for m in methods + signals] + [p["signature"] for p in props])
    type_refs = list(dict.fromkeys(include_refs + extract_type_refs(all_sigs, all_names, name)))

    if "core/database" in rel_path:
        cat = "cpp-db"
    elif "core/" in rel_path:
        cat = "cpp-platform"
    else:
        cat = "cpp-app"

    curated = DESCRIPTIONS.get(name, {})
    return {
        "id": name,
        "name": name,
        "kind": "C++ Class",
        "category": cat,
        "file": rel_path,
        "baseClass": base_class,
        "summary": curated.get("summary", f"Kelas C++ `{name}` yang didefinisikan pada `{rel_path}`."),
        "role": curated.get("role", ""),
        "usage": curated.get("usage", ""),
        "properties": props,
        "methods": methods,
        "signals": signals,
        "enums": enums,
        "relations": type_refs,
    }


def parse_qml_file(rel_path: str, all_names: set[str]) -> dict:
    path = ROOT / rel_path
    text = path.read_text(encoding="utf-8", errors="replace")
    name = path.stem

    is_singleton = "pragma Singleton" in text
    root_type = "Item"
    for line in text.splitlines():
        s = line.strip()
        if not s or s.startswith("//") or s.startswith("import ") or s.startswith("pragma "):
            continue
        rm = re.match(r"^([A-Za-z_][A-Za-z0-9_.]*)\s*\{", s)
        if rm:
            root_type = rm.group(1)
            break

    props = []
    for pm in re.finditer(r"^\s*((?:readonly\s+)?property\s+([^\s]+)\s+(\w+)(?:\s*:\s*([^\n]+))?)", text, re.MULTILINE):
        val = (pm.group(4) or "").strip()
        if len(val) > 70:
            val = val[:67] + "..."
        props.append({
            "name": pm.group(3),
            "type": pm.group(2),
            "signature": pm.group(1).strip(),
            "readonly": pm.group(1).strip().startswith("readonly"),
            "default": val,
        })

    methods = []
    for fm in re.finditer(r"^\s{4}function\s+(\w+)\s*\(([^)]*)\)", text, re.MULTILINE):
        fn_name = fm.group(1)
        if fn_name.startswith("on"):
            continue
        methods.append({
            "name": fn_name,
            "returnType": "void / variant",
            "params": " ".join(fm.group(2).split()),
            "signature": f"function {fn_name}({fm.group(2).strip()})",
            "invokable": True,
            "static": False,
            "slot": False,
        })

    signals = []
    for sm in re.finditer(r"^\s*signal\s+(\w+)\s*(?:\(([^)]*)\))?", text, re.MULTILINE):
        s_params = (sm.group(2) or "").strip()
        signals.append({
            "name": sm.group(1),
            "returnType": "signal",
            "params": s_params,
            "signature": f"signal {sm.group(1)}({s_params})",
        })

    # Detect child components / singletons referenced in QML
    rel_refs = []
    for candidate in sorted(all_names):
        if candidate == name or candidate in SKIP_TYPES:
            continue
        if re.search(rf"\b{re.escape(candidate)}\b", text):
            rel_refs.append(candidate)
    if "logger." in text and "AppController" in all_names and "AppController" not in rel_refs:
        rel_refs.append("AppController")
    if "idleChecker" in text and "IdleChecker" in all_names and "IdleChecker" not in rel_refs:
        rel_refs.append("IdleChecker")

    if "qml/theme/" in rel_path or rel_path == "qml/Main.qml":
        cat = "qml-singletons"
    elif "qml/layouts/" in rel_path or "qml/login/" in rel_path or "qml/dashboard/" in rel_path:
        cat = "qml-layouts"
    elif "qml/application_submission/" in rel_path:
        cat = "qml-appsub"
    elif "qml/components/" in rel_path:
        cat = "qml-components"
    else:
        cat = "qml-dialogs"

    kind = "QML Singleton" if is_singleton else "QML Component"
    curated = DESCRIPTIONS.get(name, {})
    return {
        "id": name,
        "name": name,
        "kind": kind,
        "category": cat,
        "file": rel_path,
        "baseClass": root_type,
        "summary": curated.get("summary", f"Komponen QML `{name}` berbasis `{root_type}` pada `{rel_path}`."),
        "role": curated.get("role", ""),
        "usage": curated.get("usage", f"{name} {{\n    // ...\n}}"),
        "properties": props,
        "methods": methods,
        "signals": signals,
        "enums": [],
        "relations": rel_refs,
    }


def extract_sqlite_and_api_docs() -> list[dict]:
    # 1. SQLite tables from DatabaseManager.cpp
    db_cpp = (ROOT / "src/core/database/DatabaseManager.cpp").read_text(encoding="utf-8", errors="replace")
    table_names = list(dict.fromkeys(re.findall(r"CREATE TABLE IF NOT EXISTS\s+(\w+)", db_cpp)))
    tables_props = []
    for tbl in table_names:
        m = re.search(rf"CREATE TABLE IF NOT EXISTS\s+{re.escape(tbl)}\s*\((.*?)\)\s*\"", db_cpp, re.DOTALL)
        cols_desc = ""
        if m:
            raw_cols = re.sub(r'"\s*\n\s*"', " ", m.group(1))
            cols_desc = " ".join(raw_cols.split())
            if len(cols_desc) > 180:
                cols_desc = cols_desc[:177] + "..."
        tables_props.append({
            "name": tbl,
            "type": "SQLite Table",
            "signature": cols_desc or f"TABLE {tbl}",
            "readonly": False,
            "default": "",
        })

    # 2. REST API endpoints from src/
    endpoints_seen: dict[str, dict] = {}
    ep_inline = re.compile(r'->(get|post|put)\(\s*m_apiClient->buildUrl\(\s*(?:QString(?:Literal)?\()?\"([^\"]+)\"')
    ep_url = re.compile(r'buildUrl\(\s*(?:QString(?:Literal)?\()?\"(/[^\"]+)\"')
    for cpp in sorted((ROOT / "src").rglob("*.cpp")):
        content = cpp.read_text(encoding="utf-8", errors="replace")
        rel_file = str(cpp.relative_to(ROOT)).replace("\\", "/")
        lines = content.splitlines()
        for idx, line in enumerate(lines):
            m = ep_inline.search(line)
            if m:
                http_method = m.group(1).upper()
                path = m.group(2)
            else:
                um = ep_url.search(line)
                if not um:
                    continue
                path = um.group(1)
                window = "\n".join(lines[idx:min(len(lines), idx + 5)])
                hm = re.search(r"->(get|post|put)\(", window)
                http_method = hm.group(1).upper() if hm else "GET/POST"
            key = f"{http_method} {path}"
            if key not in endpoints_seen:
                endpoints_seen[key] = {
                    "name": key,
                    "returnType": rel_file,
                    "params": "",
                    "signature": f"{http_method} {path}",
                    "invokable": False,
                    "static": False,
                    "slot": False,
                }

    return [
        {
            "id": "SQLiteSchema",
            "name": "SQLiteSchema (deskmon.db)",
            "kind": "Database Schema",
            "category": "data-api",
            "file": "src/core/database/DatabaseManager.cpp",
            "baseClass": "SQLite 3",
            "summary": "Daftar seluruh tabel SQLite lokal yang dikelola oleh `DatabaseManager` dan diakses melalui kelas *Repository*.",
            "role": "Menyimpan sesi pengguna, daftar task, log jendela aktif/idle, jam kerja harian, serta klasifikasi aplikasi produktif/non-produktif.",
            "usage": "-- Lokasi default Windows:\n%LOCALAPPDATA%\\Pranala\\Deskmon\\deskmon.db\n\n-- Override untuk pengujian:\nDESKMON_DB_PATH=/path/to/test.db",
            "properties": tables_props,
            "methods": [],
            "signals": [],
            "enums": [],
            "relations": ["DatabaseManager", "UserRepository", "TaskRepository", "WorkLogRepository", "WorkTimeRepository", "ProductivityAppRepository"],
        },
        {
            "id": "BackendRestApi",
            "name": "BackendRestApi & Updater Manifest",
            "kind": "REST API Spec",
            "category": "data-api",
            "file": "src/core/network/ApiClient.cpp",
            "baseClass": "HTTPS / JSON",
            "summary": "Seluruh endpoint REST API Deskmon (`https://deskmon.pranala-dt.co.id/api`) dan manifest `version.json` untuk auto-updater.",
            "role": "Endpoint diekstrak langsung dari pemanggilan `m_apiClient->buildUrl(...)` pada kode sumber C++.",
            "usage": "// Override URL API & Updater untuk staging/testing:\nDESKMON_API_BASE_URL=http://127.0.0.1:8080/api\nDESKMON_UPDATE_URL=https://example.com/version.json",
            "properties": [
                {"name": "version.json", "type": "Update Manifest", "signature": "version, releaseNotes, releasePageUrl, platforms.{windows-x64, macos-universal, linux-x64}.{url, sha256, type}", "readonly": True, "default": ""},
            ],
            "methods": list(endpoints_seen.values()),
            "signals": [],
            "enums": [],
            "relations": ["ApiClient", "AuthManager", "TaskManager", "WorkTimeTracker", "ProductivityStatsService", "UpdateManager"],
        },
    ]


def main():
    core_headers, qml_files = parse_cmake_lists()

    all_names: set[str] = set()
    for h in core_headers:
        all_names.add(Path(h).stem)
    for q in qml_files:
        all_names.add(Path(q).stem)

    items = []
    for h in core_headers:
        items.append(parse_cpp_header(h, all_names))
    for q in qml_files:
        items.append(parse_qml_file(q, all_names))
    items.extend(extract_sqlite_and_api_docs())

    # Compute reverse "usedBy" links
    used_by_map: dict[str, list[str]] = {it["id"]: [] for it in items}
    for it in items:
        for rel in it["relations"]:
            if rel in used_by_map and it["id"] not in used_by_map[rel]:
                used_by_map[rel].append(it["id"])
    for it in items:
        it["usedBy"] = sorted(used_by_map.get(it["id"], []))

    version = VERSION_FILE.read_text(encoding="utf-8").strip() if VERSION_FILE.exists() else "2.0.0.0"

    payload = {
        "project": "Deskmon",
        "version": version,
        "generatedAt": datetime.now().strftime("%Y-%m-%d %H:%M"),
        "categories": [{"id": cid, "title": title, "description": desc} for cid, title, desc in CATEGORY_META],
        "items": items,
    }

    DOCS_DIR.mkdir(parents=True, exist_ok=True)
    OUTPUT_JS.write_text(
        "// Auto-generated by scripts/generate_docs.py — do not edit manually\n"
        "window.DESKMON_DOCS = " + json.dumps(payload, indent=2, ensure_ascii=False) + ";\n",
        encoding="utf-8",
    )
    print(f"Generated {OUTPUT_JS} with {len(items)} documented objects.")


if __name__ == "__main__":
    main()

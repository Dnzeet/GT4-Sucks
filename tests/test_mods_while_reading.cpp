// Another player's mod car is installed in a lobby while the menus' cars load on threads of their own: the files are found
// throughout (vfs.h index_mutex_).

#include "test_framework.h"

#include "vfs/vfs.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

TEST(mods_scanned_while_files_are_read) {
    namespace fs = std::filesystem;
    const fs::path mods = fs::temp_directory_path() / ("gt4r_mods_while_reading_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    for (int m = 0; m < 6; ++m) {
        const fs::path files = mods / ("mod" + std::to_string(m)) / "files" / "menu";
        fs::create_directories(files);
        for (int f = 0; f < 20; ++f) std::ofstream(files / ("m" + std::to_string(m) + "_" + std::to_string(f) + ".bin")) << "car " << f;
    }
    {
        gt3r::Vfs vfs(nullptr);
        vfs.scan_mods(mods.string(), nullptr);
        std::atomic<bool> stop{false};
        std::atomic<int> missing{0}, reads{0};
        std::vector<std::thread> readers;
        for (int t = 0; t < 3; ++t)
            readers.emplace_back([&, t] {
                for (int i = t; !stop; ++i) {
                    const std::string path = "menu/m" + std::to_string(i % 6) + "_" + std::to_string(i % 20) + ".bin";
                    if (!vfs.exists(path) || !vfs.read(path)) ++missing;
                    ++reads;
                }
            });
        for (int i = 0; i < 60; ++i) vfs.scan_mods(mods.string(), nullptr), vfs.set_mod_enabled("mod0", true);
        stop = true;
        for (std::thread& t : readers) t.join();
        CHECK(reads > 0);
        CHECK(missing == 0);
    }
    std::error_code ec;
    fs::remove_all(mods, ec);
}

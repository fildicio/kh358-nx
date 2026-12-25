#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "khdays/vfs/filesystem.h"

namespace {

namespace fs = std::filesystem;

void write_file(const fs::path& path, const std::string& content) {
    fs::create_directories(path.parent_path());
    std::ofstream out{path, std::ios::binary};
    out << content;
}

std::string read_string(const std::vector<std::uint8_t>& bytes) {
    return std::string(bytes.begin(), bytes.end());
}

void expect(bool ok, const char* what) {
    if (!ok) {
        throw std::runtime_error(what);
    }
}

}  // namespace

int main() {
    const auto base = fs::temp_directory_path() / "khdays_vfs_test";
    const auto root = base / "data";
    const auto mods = base / "mods";
    try {
        fs::remove_all(base);
        // Same game path present in both data views with distinct content.
        write_file(root / "nitrofs" / "a" / "x.bin", "nitro");
        write_file(root / "decompressed" / "a" / "x.bin", "decomp");
        // A file only in nitrofs.
        write_file(root / "nitrofs" / "only.bin", "raw");

        khdays::vfs::set_data_root(root);
        khdays::vfs::set_mods_root(mods);

        // Decompressed wins over nitrofs.
        expect(read_string(khdays::vfs::read("a/x.bin")) == "decomp", "view priority");
        // Leading slash is normalized.
        expect(read_string(khdays::vfs::read("/a/x.bin")) == "decomp", "leading slash");
        // Falls through to nitrofs when that is the only view.
        expect(read_string(khdays::vfs::read("only.bin")) == "raw", "nitrofs fallback");

        // The game's own view skips the extractor's decompressed
        // copies and reads the raw NitroFS file.
        expect(khdays::vfs::resolve_original("a/x.bin") == root / "nitrofs" / "a" / "x.bin",
               "original view is raw NitroFS");
        expect(!khdays::vfs::resolve_original("missing.bin").has_value(), "original view: missing file");

        // A mod file shadows every data view.
        write_file(mods / "ZMod" / "files" / "a" / "x.bin", "mod");
        expect(read_string(khdays::vfs::read("a/x.bin")) == "mod", "mod override");
        expect(khdays::vfs::resolve_original("a/x.bin") == mods / "ZMod" / "files" / "a" / "x.bin",
               "original view: mod override");

        // A mod off by hand is not read: a .ignore file, or a name beginning with a dot.
        write_file(mods / "Ign" / "files" / "a" / "x.bin", "ignored");
        write_file(mods / "Ign" / ".ignore", "");
        write_file(mods / ".Hidden" / "files" / "a" / "x.bin", "hidden");
        expect(khdays::vfs::mod_ignored(mods / "Ign") && khdays::vfs::mod_ignored(mods / ".Hidden") &&
                   !khdays::vfs::mod_ignored(mods / "ZMod"),
               "mod_ignored");
        expect(read_string(khdays::vfs::read("a/x.bin")) == "mod", "ignored mods skipped");

        // The list set_mods gives replaces the folder's listing: its order, and only its mods.
        write_file(mods / "AMod" / "files" / "a" / "x.bin", "amod");
        expect(read_string(khdays::vfs::read("a/x.bin")) == "amod", "sorted order: AMod first");
        khdays::vfs::set_mods({mods / "ZMod", mods / "AMod"});
        expect(read_string(khdays::vfs::read("a/x.bin")) == "mod", "the list's order: ZMod first");
        khdays::vfs::set_mods({});
        expect(read_string(khdays::vfs::read("a/x.bin")) == "decomp", "an empty list: no mod read");
        khdays::vfs::set_mods_root(mods);  // the listing again
        expect(read_string(khdays::vfs::read("a/x.bin")) == "amod", "the root set again: listed again");

        // list_files: the same answers, with the folders read once and no file asked for.
        {
            const auto four = base / "four";
            write_file(four / "A" / "graphics" / "g.png", "g");      // no files/ at all
            write_file(four / "B" / "files" / "Mi" / "Wd.bin", "b");
            write_file(four / "C" / "files" / "mi" / "wd.bin", "cc");
            write_file(four / "D" / "files" / "only.bin", "dddd");
            write_file(root / "nitrofs" / "mi" / "wd.bin", "raw");
            const std::vector<fs::path> order{four / "A", four / "B", four / "C", four / "D"};
            fs::path broken;
            const auto list = [&](const fs::path& folder, const khdays::vfs::ListedEntry& each) {
                std::error_code ec;
                if (!fs::is_directory(folder, ec) || folder == broken) {
                    return false;
                }
                for (const auto& e : fs::directory_iterator(folder)) {
                    each(e.path().filename().string().c_str(), e.is_directory(), e.is_directory() ? 0 : e.file_size());
                }
                return true;
            };
            khdays::vfs::set_mods(order);
            expect(khdays::vfs::list_files(list) >= 6, "the listing: every file");
            const auto first = khdays::vfs::resolve_original("mi/wd.bin");
            expect(first && *first == four / "B" / "files" / "mi" / "wd.bin", "listed: the first mod, any case");
            expect(khdays::vfs::resolve_original("only.bin") == four / "D" / "files" / "only.bin", "listed: a later mod");
            expect(khdays::vfs::resolve_original("a/x.bin") == root / "nitrofs" / "a" / "x.bin", "listed: the game's");
            expect(!khdays::vfs::resolve_original("missing.bin"), "listed: missing");
            expect(khdays::vfs::find_in_mods("graphics/g.png") == four / "A" / "graphics" / "g.png", "outside files/");
            expect(khdays::vfs::listed_size(root / "nitrofs" / "a" / "x.bin") == std::uintmax_t{5}, "listed: the size");
            expect(!khdays::vfs::listed_size(four / "D" / "files" / "only.bin"), "a mod's size is not the game's");
            // answered from memory: the file gone, the answer the same
            fs::remove(four / "D" / "files" / "only.bin");
            expect(khdays::vfs::resolve_original("only.bin") == four / "D" / "files" / "only.bin", "no question asked");
            write_file(four / "D" / "files" / "only.bin", "dddd");
            // a files/ that cannot be read to its end is asked file by file
            broken = four / "D" / "files";
            khdays::vfs::list_files(list);
            expect(khdays::vfs::resolve_original("only.bin") == four / "D" / "files" / "only.bin", "unread: asked");
            khdays::vfs::set_mods({four / "A"});
            expect(khdays::vfs::resolve_original("only.bin") == root / "nitrofs" / "only.bin", "new mods: forgotten");
            khdays::vfs::set_mods_root(mods);
        }

        // Missing files and path traversal.
        expect(!khdays::vfs::exists("does/not/exist"), "missing file");
        expect(!khdays::vfs::resolve("../escape").has_value(), "traversal rejected");
        // An absolute path to a real file outside the root must not resolve
        // either (on Windows it carries a drive root name).
        const auto outside = base / "outside.bin";
        write_file(outside, "outside");
        expect(!khdays::vfs::resolve(outside.generic_string()).has_value(), "absolute path rejected");

        bool threw = false;
        try {
            khdays::vfs::read("nope");
        } catch (const std::exception&) {
            threw = true;
        }
        expect(threw, "read throws on missing");

        fs::remove_all(base);
        std::cout << "VFS test passed\n";
        return 0;
    } catch (const std::exception& error) {
        fs::remove_all(base);
        std::cerr << "VFS test failed: " << error.what() << '\n';
        return 1;
    }
}

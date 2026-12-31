#pragma once
#include "standalone_test.hpp"
#include "natives_internal.hpp"
#include "slrr/game_path.hpp"
#include "slrr/natives_boot.hpp"

#include <atomic>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "test_process.hpp"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace {
namespace fs = std::filesystem;
// The base outlives every member of Fixture, including the RPK payload
// streams. Windows cannot remove the directory while those files are open.
struct FixtureDirectory {
  const fs::path base = fs::absolute("build/save-io-fixtures");
  fs::path root;
  FixtureDirectory() {
    static std::atomic<unsigned> serial{0};
    const auto prefix = "test-" + std::to_string(slrr::standalone::process_id()) + "-";
    fs::create_directories(base);
    // PIDs are reused. Claim a new directory without touching old fixtures.
    do {
      root = base / (prefix + std::to_string(++serial));
    } while (!fs::create_directory(root));
  }
  FixtureDirectory(const FixtureDirectory&) = delete;
  FixtureDirectory& operator=(const FixtureDirectory&) = delete;
  ~FixtureDirectory() {
    if (root.parent_path() == base && root.filename().string().starts_with("test-")) {
      std::error_code ec;
      fs::remove_all(root, ec);
    }
  }
};

struct Fixture : FixtureDirectory {
  slrr::NativeRegistry registry;
  slrr::Jvm vm{&registry};
  slrr::RpkIndex packs;
  slrr::SectionMachine sections{&vm};
  slrr::Object file, name;
  Fixture() {
    vm.set_game_root(root.string());
    packs.set_root(root.string());
    slrr::register_io_natives(vm, packs, sections);
    file.fields["name"] = slrr::Value::make_obj(&name);
  }
  // Keep the VM and any file writes in this fixture. Preserve the domain
  // directories and original spelling of installed classes on every host.
  void copy_game_classes(const fs::path& game) const {
    for (const auto& entry : fs::recursive_directory_iterator(game)) {
      if (!entry.is_regular_file() || slrr::game_lower(entry.path().extension().string()) != ".class")
        continue;
      const auto out = root / entry.path().lexically_relative(game);
      fs::create_directories(out.parent_path());
      fs::copy_file(entry.path(), out);
    }
  }
  ~Fixture() {
    slrr::g_host_files.erase(&file);
  }
  slrr::Value invoke(const char* method, const char* signature,
                     const std::vector<slrr::Value>& args = {}, slrr::Object* receiver = nullptr) {
    return registry.invoke("java.io.File", method, signature, receiver, args);
  }
  int erase(const std::string& relative) {
    slrr::Object path; path.str = relative;
    return invoke("delete", "(Ljava.lang.String;)I", {slrr::Value::make_obj(&path)}).v.i;
  }
  int open(const std::string& relative, int mode) {
    name.str = relative;
    return invoke("open", "(I)I", {slrr::Value::make_int(mode)}, &file).v.i;
  }
  int write_int(int value) {return invoke("write", "(I)I", {slrr::Value::make_int(value)}, &file).v.i;}
  void close() {invoke("close", "()V", {}, &file);}
  int read_int() {return invoke("readInt", "()I", {}, &file).v.i;}
  int read_resource() {return invoke("readResID", "()I", {}, &file).v.i;}
  int write_resource(int32_t id, int restype = 0) {
    slrr::Object resource;
    resource.fields["id"] = slrr::Value::make_int(id);
    resource.fields["typeof"] = slrr::Value::make_int(restype);
    return invoke("write", "(Ljava.util.resource.ResourceRef;)I",
                  {slrr::Value::make_obj(&resource)}, &file).v.i;
  }
  void sentinel(const fs::path& path) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary); out << "keep";
    SLRR_REQUIRE(bool(out));
  }
};
} // namespace

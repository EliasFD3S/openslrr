"""Configure the real project offline with isolated dependency layouts.
Pass --build-dir for a configured build. Uses its dependency sources read-only.
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
from test_version_build import windows_tools

REPO = Path(__file__).resolve().parents[1]


def link_directory(destination, source):
    if os.name != 'nt':
        destination.symlink_to(source, target_is_directory=True)
        return
    result = subprocess.run(['cmd', '/c', 'mklink', '/J', str(destination), str(source)],
                            text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if result.returncode:
        raise AssertionError(result.stdout)


def compiler_commands(database):
    # SDL_mixer used to turn on -fPIC after configuring SDL and the host.
    # Catch a flag change that would rebuild both on the next configure.
    return sorted(entry['command'] for entry in json.loads(database.read_text(encoding='utf-8'))
                  if Path(entry['file']).name in ('game_path.cpp', 'SDL.c'))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--baseline-ref')
    parser.add_argument('--build-dir', type=Path, default=REPO / 'build')
    for dep in ('bgfx', 'bimg', 'bx'):
        parser.add_argument('--' + dep + '-source', type=Path)
    args = parser.parse_args()
    build = args.build_dir.resolve()
    cache = build / '_deps'
    env = os.environ.copy()
    env.pop('SLRR_TOOLS_CACHE_DIR', None)
    if os.name == 'nt':
        cmake, visual_studio, arch = windows_tools(env)
        generator = ['-G', visual_studio, '-A', arch]
    else:
        cmake = 'cmake'
        generator = ['-G', 'Ninja', '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON']
    wrapper_source = REPO / 'third_party/bgfx.cmake'
    if not (wrapper_source / 'CMakeLists.txt').is_file():
        wrapper_source = cache / 'bgfx_cmake-src'
    deps = {}
    for dep in ('bgfx', 'bimg', 'bx'):
        path = getattr(args, dep + '_source') or cache / (dep + '-src')
        if not path.exists():
            path = wrapper_source / dep
        if not (path / 'include' / dep / (dep + '.h')).exists():
            raise RuntimeError('Supply existing pinned sources with --' + dep + '-source')
        deps[dep] = path.resolve()
    overrides = []
    for name in ('sdl3', 'sdl3_mixer', 'boost'):
        path = cache / (name + '-src')
        if (path / 'CMakeLists.txt').is_file():
            overrides.append('-DFETCHCONTENT_SOURCE_DIR_' + name.upper() + '=' + str(path))
    overrides.append('-DSLRR_FETCH_BOOST=' + ('ON' if (cache / 'boost-src/CMakeLists.txt').exists() else 'OFF'))
    if args.baseline_ref:
        rule = subprocess.check_output(['git', 'show', args.baseline_ref + ':CMakeLists.txt'], cwd=REPO).decode('utf-8')
    else:
        rule = (REPO / 'CMakeLists.txt').read_text(encoding='utf-8')
    root = Path(tempfile.mkdtemp(prefix='cmake114 fixtures ', dir=build))
    failures = 0

    def run(command, log):
        result = subprocess.run(command, env=env, text=True, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT)
        log.write_text(result.stdout, encoding='utf-8')
        return result

    # Execute the exact production guard, independently of installed compilers.
    start = rule.index('if(NOT CMAKE_SIZEOF_VOID_P')
    guard = rule[start:rule.index('endif()', start) + len('endif()')]
    for name, system, msvc, size, arch, accepted in (
        ('msvc-x64', 'Windows', True, 8, 'x64', True),
        ('mingw-x64', 'Windows', False, 8, '', False),
        ('msvc-arm64', 'Windows', True, 8, 'ARM64', True),
        ('msvc-x86', 'Windows', True, 4, 'X86', False),
        ('linux-x64', 'Linux', False, 8, '', True),
        ('linux-arm64', 'Linux', False, 8, 'ARM64', True),
        ('mac-arm64', 'Darwin', False, 8, 'arm64', True),
        ('linux-x86', 'Linux', False, 4, 'x86', False),
        ('unsupported', 'Other', False, 8, '', False),
    ):
        script = root / (name + '.cmake')
        script.write_text(f'cmake_minimum_required(VERSION 3.21)\nset(CMAKE_SYSTEM_NAME {system})\n'
                          f'set(WIN32 {int(system == "Windows")})\nset(MSVC {int(msvc)})\n'
                          f'set(CMAKE_SIZEOF_VOID_P {size})\n'
                          f'set(CMAKE_CXX_COMPILER_ARCHITECTURE_ID "{arch}")\n' + guard, encoding='utf-8')
        result = run([cmake, '-P', str(script)], root / (name + '.log'))
        ok = (result.returncode == 0) == accepted
        failures += not ok
        print(('PASS' if ok else 'FAIL'), 'guard', name)

    for case in ('default-cache', 'custom-cache', 'source-overrides', 'in-tree', 'relative-explicit'):
        source = root / case / 'source with spaces'
        binary = root / case / 'build with spaces'
        source.mkdir(parents=True)
        (source / 'CMakeLists.txt').write_text(rule, encoding='utf-8')
        for directory in ('src', 'include', 'shaders', 'cmake', 'patch', 'tools'):
            link_directory(source / directory, REPO / directory)
        shutil.copyfile(REPO / 'slrr_host.rc', source / 'slrr_host.rc')
        (source / 'third_party').mkdir()
        link_directory(source / 'third_party/slrrc', REPO / 'third_party/slrrc')
        wrapper = source / 'third_party/bgfx.cmake'
        shutil.copytree(wrapper_source, wrapper,
                        ignore=lambda directory,names: [name for name in names if name == '.git' or
                            (Path(directory) == wrapper_source and name in deps)])
        # The checks here are about paths, not the bgfx fork pin (#717).
        options = ['-DFETCHCONTENT_FULLY_DISCONNECTED=ON', '-DSLRR_BGFX_ANY_COMMIT=ON'] + overrides
        expected = {}
        for dep, path in deps.items():
            if case in ('default-cache', 'custom-cache'):
                cache = binary / '_deps' if case == 'default-cache' else root / case / 'shared cache'
                cache.mkdir(parents=True, exist_ok=True)
                link_directory(cache / (dep + '-src'), path)
                expected[dep] = cache / (dep + '-src')
                if case == 'custom-cache' and dep == 'bgfx':
                    options.append('-DFETCHCONTENT_BASE_DIR=' + str(cache))
            elif case == 'source-overrides':
                options.append('-DFETCHCONTENT_SOURCE_DIR_' + dep.upper() + '=' + str(path))
                expected[dep] = path
            elif case == 'in-tree':
                link_directory(wrapper / dep, path)
                expected[dep] = wrapper / dep
            else:
                options.append('-D' + dep.upper() + '_DIR=' + os.path.relpath(path, wrapper))
                expected[dep] = path
        result = run([cmake, '-S', str(source), '-B', str(binary)] + generator + options,
                     root / (case + '.log'))
        ok = result.returncode == 0
        if ok:
            project_file = 'slrr_runtime.vcxproj' if os.name == 'nt' else 'compile_commands.json'
            project = (binary / project_file).read_text(encoding='utf-8-sig').replace('\\', '/')
            bgfx = expected['bgfx'].as_posix()
            bimg = expected['bimg'].as_posix()
            ok = all(path in project for path in (
                bgfx + '/3rdparty/dear-imgui/imgui.cpp', bgfx + '/src', bimg + '/3rdparty'))
        if ok and case == 'default-cache' and os.name != 'nt':
            database = binary / 'compile_commands.json'
            first = compiler_commands(database)
            result = run([cmake, '-S', str(source), '-B', str(binary)], root / 'reconfigure.log')
            ok = result.returncode == 0 and len(first) >= 2 and first == compiler_commands(database)
            print(('PASS' if ok else 'FAIL'), 'stable compiler commands on reconfigure')
        failures += not ok
        print(('PASS' if ok else 'FAIL'), 'configure/generated paths', case)
    print(f'{14 - failures}/14 passed; fixtures: {root}')
    return 1 if failures else 0


if __name__ == '__main__':
    raise SystemExit(main())

#!/usr/bin/env python3
"""Unified cross-platform C++20 build and test driver for FluxRTC.

Build directory layout:
  build/<platform>-<arch>-<config>-<compiler>/
  build/vcpkg_installed/<profile>/

Examples:
  python3 ci/build.py                                         # Host release build (MbedTLS)
  python3 ci/build.py --config debug --run-tests              # Host debug build + run CTest
  python3 ci/build.py --tls openssl --run-tests               # Host build with OpenSSL + CTest
  python3 ci/build.py --platform mac --arch arm64             # macOS arm64
  python3 ci/build.py --platform ios --arch arm64             # iOS arm64
  python3 ci/build.py --platform ios --ios-simulator          # iOS simulator
  python3 ci/build.py --platform android --arch arm64         # Android arm64-v8a (uses ANDROID_NDK_HOME)
  python3 ci/build.py --platform linux --arch arm64           # Linux aarch64 cross-compile
  python3 ci/build.py --platform win --arch x64 --clang       # Windows x64 Clang
  python3 ci/build.py --platform win --arch x64 --msvc        # Windows x64 MSVC
"""

from __future__ import annotations

import argparse
import os
import platform
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Dict, List, NoReturn, Optional, Sequence

sys.path.insert(0, str(Path(__file__).resolve().parent))
import vcpkg_cache as vc  # noqa: E402

SUPPORTED_PLATFORMS = ("win", "mac", "linux", "ios", "android", "ohos")
SUPPORTED_ARCHES = ("x64", "arm64", "arm32", "mips32", "mips64")

CMAKE_TARGET_ALIASES: Dict[str, str] = {
    "fluxrtc": "FluxRTC",
    "util": "fluxrtc_util_obj",
    "core": "fluxrtc_core_obj",
    "whip": "fluxrtc_whip_obj",
    "media": "fluxrtc_media_obj",
    "tests": "test_annexb_roundtrip",
}


def _supports_color() -> bool:
    return sys.stdout.isatty() and os.environ.get("NO_COLOR") is None


def _log(level: str, color: str, message: str, stream=None) -> None:
    out = stream or sys.stdout
    if _supports_color() and out is sys.stdout:
        print(f"\033[{color}m[{level}]\033[0m {message}", file=out, flush=True)
    else:
        print(f"[{level}] {message}", file=out, flush=True)


def print_info(message: str) -> None:
    _log("INFO", "0;34", message)


def print_success(message: str) -> None:
    _log("SUCCESS", "0;32", message)


def print_warning(message: str) -> None:
    _log("WARNING", "1;33", message)


def print_error(message: str) -> None:
    _log("ERROR", "0;31", message, stream=sys.stderr)


def fail(message: str) -> NoReturn:
    print_error(message)
    sys.exit(1)


def detect_host_os() -> str:
    system = platform.system().lower()
    if system == "windows":
        return "win"
    if system == "darwin":
        return "mac"
    if system == "linux":
        return "linux"
    return "unknown"


def detect_host_arch() -> str:
    machine = platform.machine().lower()
    if machine in ("x86_64", "amd64"):
        return "x64"
    if machine in ("aarch64", "arm64"):
        return "arm64"
    if machine.startswith("arm"):
        return "arm32"
    return "x64"


def resolve_vcpkg_triplet(target_platform: str, target_arch: str, *, ios_simulator: bool = False) -> str:
    if target_platform == "win":
        return "arm64-windows" if target_arch == "arm64" else "x64-windows"
    if target_platform == "mac":
        return "arm64-osx" if target_arch == "arm64" else "x64-osx"
    if target_platform == "linux":
        if target_arch == "arm64":
            return "arm64-linux"
        if target_arch == "arm32":
            return "arm-linux"
        return "x64-linux"
    if target_platform == "ios":
        if ios_simulator:
            return "arm64-ios-simulator" if target_arch == "arm64" else "x64-ios"
        return "arm64-ios"
    if target_platform == "android":
        if target_arch == "x64":
            return "x64-android"
        if target_arch == "arm32":
            return "arm-neon-android"
        return "arm64-android"
    if target_platform == "ohos":
        return "x64-ohos" if target_arch == "x64" else "arm64-ohos"
    return f"{target_arch}-{target_platform}"


def resolve_android_ndk(explicit: Optional[str]) -> Path:
    if explicit:
        p = Path(explicit)
        if not p.is_dir():
            fail(f"Android NDK path does not exist: {explicit}")
        return p.resolve()
    for var in ("ANDROID_NDK_HOME", "ANDROID_NDK", "NDK_HOME", "NDK_ROOT"):
        val = os.environ.get(var, "").strip()
        if val:
            p = Path(val)
            if not p.is_dir():
                fail(f"Android NDK path does not exist ({var}): {val}")
            return p.resolve()
    fail("Android NDK not found. Set ANDROID_NDK_HOME or pass --android-ndk.")


def resolve_ohos_sdk(explicit: Optional[str]) -> Path:
    candidates_raw = [explicit] if explicit else [
        os.environ.get(v, "").strip() for v in ("OHOS_SDK_ROOT", "OHOS_SDK_HOME", "DEVECO_SDK_HOME")
    ]
    for raw in candidates_raw:
        if not raw:
            continue
        base = Path(raw)
        for cand in (base, base / "sdk" / "default" / "openharmony", base / "default" / "openharmony"):
            if (cand / "native" / "build" / "cmake" / "ohos.toolchain.cmake").is_file():
                return cand.resolve()
    fail("OHOS SDK toolchain not found. Set OHOS_SDK_ROOT or pass --ohos-sdk.")


def detect_apple_tools(env: Dict[str, str]) -> List[str]:
    """Locate clang/clang++/make/ar/ranlib and MacOSX SDK cleanly on macOS."""
    args: List[str] = []
    if platform.system() != "Darwin":
        return args
    clt = Path("/Library/Developer/CommandLineTools")
    if clt.is_dir() and not env.get("DEVELOPER_DIR"):
        env["DEVELOPER_DIR"] = str(clt)
    for base in (
        clt,
        Path("/Applications/Xcode.app/Contents/Developer/Toolchains/XcodeDefault.xctoolchain"),
    ):
        cc = base / "usr/bin/clang"
        cxx = base / "usr/bin/clang++"
        if cc.is_file() and cxx.is_file():
            args.append(f"-DCMAKE_C_COMPILER={cc.as_posix()}")
            args.append(f"-DCMAKE_CXX_COMPILER={cxx.as_posix()}")
            for tool, var in (("make", "CMAKE_MAKE_PROGRAM"), ("ar", "CMAKE_AR"), ("ranlib", "CMAKE_RANLIB")):
                t = base / "usr/bin" / tool
                if t.is_file():
                    args.append(f"-D{var}={t.as_posix()}")
            break
    for sdk in (
        Path("/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk"),
        Path("/Applications/Xcode.app/Contents/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"),
    ):
        if sdk.is_dir():
            args.append(f"-DCMAKE_OSX_SYSROOT={sdk.as_posix()}")
            break
    return args


def run_step(cmd: Sequence[str], env: Dict[str, str], cwd: Optional[Path] = None) -> None:
    print_info(f"$ {' '.join(cmd)}")
    subprocess.run(list(cmd), env=env, cwd=cwd, check=True)


def parse_args(argv: Optional[Sequence[str]] = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="FluxRTC unified cross-platform C++20 build & test driver")
    parser.add_argument("--platform", choices=SUPPORTED_PLATFORMS, default=None, help="Target platform (default: host)")
    parser.add_argument("--arch", choices=SUPPORTED_ARCHES, default=None, help="Target CPU arch (default: host)")
    parser.add_argument("--config", choices=("debug", "release", "relwithdebinfo"), default="release", help="Build config (default: release)")
    parser.add_argument("--clang", action="store_true", help="Select Clang compiler")
    parser.add_argument("--msvc", action="store_true", help="Select MSVC compiler (Windows)")
    parser.add_argument("--gcc", action="store_true", help="Select GCC compiler")
    parser.add_argument("--ios-simulator", action="store_true", help="Build for iOS Simulator")
    parser.add_argument("--tls", choices=("mbedtls", "openssl"), default="mbedtls", help="TLS/DTLS backend (default: mbedtls)")
    parser.add_argument("--no-datachannel", action="store_true", help="Disable WebRTC DataChannel (usrsctp)")
    parser.add_argument("--no-h265", action="store_true", help="Disable H.265/HEVC support")
    parser.add_argument("--enable-audio-dsp", action="store_true", help="Enable optional Speex audio DSP")
    parser.add_argument("--target", dest="cmake_targets", action="append", default=[], help="CMake target alias or name (repeatable: util, core, whip, sdk, tests)")
    parser.add_argument("--build-tests", action="store_true", help="Build unit tests")
    parser.add_argument("--run-tests", "--test", dest="run_tests", action="store_true", help="Build and run unit tests via CTest")
    parser.add_argument("--verbose-tests", action="store_true", help="Show verbose CTest output")
    parser.add_argument("--clean", action="store_true", help="Clean build directory before configuring")
    parser.add_argument("--reconfigure", action="store_true", help="Force CMake reconfigure")
    parser.add_argument("--jobs", "-j", type=int, default=os.cpu_count() or 4, help="Parallel build jobs")
    parser.add_argument("--generator", "-G", default=None, help="CMake generator override (e.g. Ninja)")
    parser.add_argument("--vcpkg-root", default=None, help="Explicit VCPKG_ROOT path")
    parser.add_argument("--vcpkg-triplet", default=None, help="Explicit vcpkg target triplet")
    parser.add_argument("--skip-vcpkg", action="store_true", help="Reuse installed vcpkg dir without manifest install")
    parser.add_argument("--rebuild-vcpkg", action="store_true", help="Force vcpkg manifest reinstall")
    parser.add_argument("--no-vcpkg", action="store_true", help="Build without vcpkg (rely on system find_package or util/tests only)")
    parser.add_argument("--no-core", action="store_true", help="Skip fluxrtc_core/whip (useful for standalone util + Annex-B unit tests)")
    parser.add_argument("--android-ndk", default=None, help="Android NDK path")
    parser.add_argument("--android-api", default="24", help="Android API level (default: 24)")
    parser.add_argument("--ohos-sdk", default=None, help="OpenHarmony SDK path")
    parser.add_argument("--build-dir", default=None, help="Override build directory")
    parser.add_argument("--extra-cmake", action="append", default=[], help="Extra CMake argument (repeatable, e.g. --extra-cmake=-DFOO=1)")
    return parser.parse_args(argv)


def main(argv: Optional[Sequence[str]] = None) -> int:
    args = parse_args(argv)
    project_root = Path(__file__).resolve().parent.parent
    toolchain_dir = project_root / "cmake" / "toolchains"
    env = os.environ.copy()

    # On macOS/Linux, ensure standard Homebrew/system bin directories precede depot_tools
    # so vcpkg/meson picks up native ninja instead of Chromium's depot_tools wrapper.
    if os.name == "posix" and "PATH" in env:
        path_parts = [p for p in env["PATH"].split(os.pathsep) if p]
        depot_parts = [p for p in path_parts if "depot_tools" in p]
        if depot_parts:
            other_parts = [p for p in path_parts if "depot_tools" not in p]
            env["PATH"] = os.pathsep.join(other_parts + depot_parts)

    host_os = detect_host_os()
    host_arch = detect_host_arch()
    target_platform = args.platform or host_os
    if target_platform not in SUPPORTED_PLATFORMS:
        fail(f"Unsupported platform: {target_platform}")

    target_arch = args.arch
    if not target_arch:
        target_arch = "arm64" if target_platform in ("ios", "android", "ohos") else host_arch

    if args.ios_simulator and target_platform != "ios":
        fail("--ios-simulator is only valid with --platform ios.")

    chosen_compilers = [c for c, flag in (("clang", args.clang), ("msvc", args.msvc), ("gcc", args.gcc)) if flag]
    if len(chosen_compilers) > 1:
        fail(f"Conflicting compiler flags: {', '.join(chosen_compilers)}")
    if chosen_compilers:
        compiler_name = chosen_compilers[0]
    elif target_platform in ("mac", "ios", "android", "ohos"):
        compiler_name = "clang"
    elif target_platform == "win":
        compiler_name = "msvc"
    else:
        compiler_name = "gcc"

    config_map = {"debug": "Debug", "release": "Release", "relwithdebinfo": "RelWithDebInfo"}
    cmake_build_type = config_map[args.config]

    is_cross = (target_platform != host_os) or (
        target_platform == "mac" and target_arch != host_arch
    )
    run_tests = args.run_tests
    build_tests = args.build_tests or run_tests or ("tests" in args.cmake_targets)
    if is_cross and run_tests:
        print_warning("Cross-compiling: skipping CTest execution on host.")
        run_tests = False

    # Build directory convention: build/<platform>-<arch>[-simulator]-<config>-<compiler>
    sim_tag = "-simulator" if args.ios_simulator else ""
    build_dir = (
        Path(args.build_dir).resolve()
        if args.build_dir
        else project_root / "build" / f"{target_platform}-{target_arch}{sim_tag}-{args.config}-{compiler_name}"
    )

    if args.clean and build_dir.exists():
        print_info(f"Cleaning {build_dir.as_posix()}")
        shutil.rmtree(build_dir)
    build_dir.mkdir(parents=True, exist_ok=True)

    build_core = not args.no_core
    cmake_args: List[str] = [
        f"-DCMAKE_BUILD_TYPE={cmake_build_type}",
        f"-DFLUX_TLS_BACKEND={args.tls}",
        f"-DFLUX_ENABLE_DATACHANNEL={'OFF' if args.no_datachannel else 'ON'}",
        f"-DFLUX_ENABLE_H265={'OFF' if args.no_h265 else 'ON'}",
        f"-DFLUX_BUILD_CORE={'ON' if build_core else 'OFF'}",
        f"-DFLUX_ENABLE_AUDIO_DSP={'ON' if args.enable_audio_dsp else 'OFF'}",
        f"-DFLUX_BUILD_TESTS={'ON' if build_tests else 'OFF'}",
    ]

    # Platform toolchain selection
    chainload_toolchain: Optional[Path] = None
    if target_platform == "android":
        ndk = resolve_android_ndk(args.android_ndk)
        chainload_toolchain = ndk / "build" / "cmake" / "android.toolchain.cmake"
        abi_map = {"arm64": "arm64-v8a", "arm32": "armeabi-v7a", "x64": "x86_64"}
        cmake_args += [
            f"-DANDROID_ABI={abi_map.get(target_arch, target_arch)}",
            f"-DANDROID_PLATFORM=android-{args.android_api}",
        ]
    elif target_platform == "ohos":
        sdk = resolve_ohos_sdk(args.ohos_sdk)
        chainload_toolchain = sdk / "native" / "build" / "cmake" / "ohos.toolchain.cmake"
        abi_map = {"arm64": "arm64-v8a", "x64": "x86_64"}
        cmake_args.append(f"-DOHOS_ARCH={abi_map.get(target_arch, target_arch)}")
    elif target_platform == "ios":
        tc = toolchain_dir / "ios64.cmake"
        if tc.is_file():
            chainload_toolchain = tc
        if args.ios_simulator:
            cmake_args.append("-DCMAKE_OSX_SYSROOT=iphonesimulator")
    elif target_platform == "mac":
        cmake_args += detect_apple_tools(env)
        cmake_args.append(f"-DCMAKE_OSX_ARCHITECTURES={'arm64' if target_arch == 'arm64' else 'x86_64'}")
    elif target_platform == "linux":
        tc_map = {
            "arm64": toolchain_dir / "aarch64.cmake",
            "arm32": toolchain_dir / "arm32.cmake",
            "mips32": toolchain_dir / "mips32.cmake",
            "mips64": toolchain_dir / "mips64.cmake",
        }
        if target_arch in tc_map and tc_map[target_arch].is_file():
            chainload_toolchain = tc_map[target_arch]
        if compiler_name == "clang":
            cmake_args += ["-DCMAKE_C_COMPILER=clang", "-DCMAKE_CXX_COMPILER=clang++"]
        elif compiler_name == "gcc" and not chainload_toolchain:
            cmake_args += ["-DCMAKE_C_COMPILER=gcc", "-DCMAKE_CXX_COMPILER=g++"]
    elif target_platform == "win":
        if compiler_name == "clang":
            cmake_args += ["-DCMAKE_C_COMPILER=clang", "-DCMAKE_CXX_COMPILER=clang++"]

    # vcpkg manifest mode integration (with hash caching via ci/vcpkg_cache.py)
    vcpkg_root_raw = args.vcpkg_root or env.get("VCPKG_ROOT", "").strip()
    use_vcpkg = (not args.no_vcpkg) and bool(vcpkg_root_raw)
    vcpkg_installed_dir: Optional[Path] = None
    vcpkg_manifest_hash = ""
    should_install_vcpkg = False

    if use_vcpkg:
        vcpkg_root = Path(vcpkg_root_raw).resolve()
        vcpkg_toolchain = vcpkg_root / "scripts" / "buildsystems" / "vcpkg.cmake"
        if not vcpkg_toolchain.is_file():
            fail(f"Invalid VCPKG_ROOT: {vcpkg_root} (vcpkg.cmake not found)")
        else:
            vc.apply_stable_vcpkg_env(env)
            features = [args.tls]
            if not args.no_datachannel:
                features.append("datachannel")
            if args.enable_audio_dsp:
                features.append("audio-dsp")

            triplet = args.vcpkg_triplet or resolve_vcpkg_triplet(
                target_platform, target_arch, ios_simulator=args.ios_simulator
            )
            host_triplet = resolve_vcpkg_triplet(host_os, host_arch)
            vcpkg_profile = f"{target_platform}-{target_arch}{sim_tag}-{compiler_name}-{args.tls}"
            vcpkg_installed_dir = project_root / "build" / "vcpkg_installed" / vcpkg_profile

            vcpkg_manifest_hash = vc.compute_vcpkg_manifest_fingerprint(
                manifest_dir=project_root,
                features=features,
                triplet=triplet,
                host_triplet=host_triplet,
                overlays=[project_root / "ci" / "vcpkg-ports"],
                vcpkg_root=vcpkg_root,
                env=env,
            )
            should_install_vcpkg, reason, warning = vc.resolve_vcpkg_manifest_install(
                vcpkg_installed_dir=vcpkg_installed_dir,
                manifest_hash=vcpkg_manifest_hash,
                skip_vcpkg=args.skip_vcpkg,
                rebuild_vcpkg=args.rebuild_vcpkg,
            )
            if warning:
                print_warning(warning)
            elif reason == "unchanged":
                print_info(f"vcpkg manifest unchanged (hash={vcpkg_manifest_hash[:12]}); reusing installed packages.")

            cmake_args += [
                f"-DCMAKE_TOOLCHAIN_FILE={vcpkg_toolchain.as_posix()}",
                "-DVCPKG_MANIFEST_MODE=ON",
                f"-DVCPKG_MANIFEST_INSTALL={'ON' if should_install_vcpkg else 'OFF'}",
                "-DVCPKG_MANIFEST_NO_DEFAULT_FEATURES=ON",
                f"-DVCPKG_MANIFEST_FEATURES={';'.join(features)}",
                f"-DVCPKG_MANIFEST_DIR={project_root.as_posix()}",
                f"-DVCPKG_INSTALLED_DIR={vcpkg_installed_dir.as_posix()}",
                f"-DVCPKG_TARGET_TRIPLET={triplet}",
                f"-DVCPKG_HOST_TRIPLET={host_triplet}",
            ]
            if chainload_toolchain is not None:
                cmake_args.append(f"-DVCPKG_CHAINLOAD_TOOLCHAIN_FILE={chainload_toolchain.as_posix()}")

    if not use_vcpkg:
        if chainload_toolchain is not None:
            cmake_args.append(f"-DCMAKE_TOOLCHAIN_FILE={chainload_toolchain.as_posix()}")

    cmake_args += args.extra_cmake

    # Configure-state caching
    cache_file = build_dir / "CMakeCache.txt"
    state_file = build_dir / ".fluxrtc_configure_state"
    state_lines = [
        f"generator={args.generator or ''}",
        *(a for a in cmake_args if not a.startswith("-DVCPKG_MANIFEST_INSTALL=")),
        f"vcpkg_hash={vcpkg_manifest_hash}",
    ]
    configure_state = "\n".join(state_lines)

    print_info(f"Platform:  {target_platform} ({target_arch}{sim_tag})")
    print_info(f"Config:    {cmake_build_type} | Compiler: {compiler_name} | TLS: {args.tls}")
    print_info(f"Build dir: {build_dir.as_posix()}")
    if use_vcpkg and vcpkg_installed_dir is not None:
        print_info(f"vcpkg:     {vcpkg_installed_dir.as_posix()} (install={'ON' if should_install_vcpkg else 'OFF'})")
    else:
        print_info("vcpkg:     disabled (using system packages / standalone util+tests)")

    need_configure = (
        args.clean
        or args.reconfigure
        or should_install_vcpkg
        or not cache_file.is_file()
        or not state_file.is_file()
        or state_file.read_text(encoding="utf-8", errors="replace").strip() != configure_state.strip()
    )

    if need_configure:
        cfg_cmd = ["cmake"]
        if args.generator:
            cfg_cmd += ["-G", args.generator]
        cfg_cmd += [*cmake_args, "-S", project_root.as_posix(), "-B", build_dir.as_posix()]
        run_step(cfg_cmd, env=env)
        if should_install_vcpkg and vcpkg_installed_dir is not None:
            vc.record_vcpkg_manifest_hash(vcpkg_installed_dir, vcpkg_manifest_hash)
        state_file.write_text(configure_state + "\n", encoding="utf-8")
    else:
        print_info("Reusing existing CMake configuration (pass --reconfigure to force).")

    build_cmd = [
        "cmake",
        "--build",
        build_dir.as_posix(),
        "--config",
        cmake_build_type,
        "--parallel",
        str(args.jobs),
    ]
    if args.cmake_targets:
        resolved = [CMAKE_TARGET_ALIASES.get(t, t) for t in args.cmake_targets]
        build_cmd += ["--target", *resolved]

    run_step(build_cmd, env=env)
    print_success("Build completed.")

    if run_tests:
        ctest_cmd = ["ctest", "--test-dir", build_dir.as_posix(), "-C", cmake_build_type, "--output-on-failure"]
        if args.verbose_tests:
            ctest_cmd.append("--verbose")
        run_step(ctest_cmd, env=env)
        print_success("All tests passed.")

    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        print_error(f"BUILD FAILED: {exc}")
        sys.exit(1)

Import("env")
import datetime
import hashlib
import os
import re
import shutil
import zipfile

def read_app_version(project_dir):
    cfg_path = os.path.join(project_dir, "src", "config.h")
    if os.path.exists(cfg_path):
        with open(cfg_path, "r", encoding="utf-8", errors="ignore") as f:
            m = re.search(r'#define\s+APP_VERSION\s+"([^"]+)"', f.read())
            if m:
                return m.group(1).strip()
    return "0.0.0"

def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()

def create_source_snapshot(project_dir, zip_path):
    include_files = [
        "platformio.ini",
        "CMakeLists.txt",
        "sdkconfig.defaults",
        "partitions_m5launcher.csv",
        "CHANGELOG.md",
        "README.md",
    ]
    include_dirs = ["src", "scripts"]
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as zf:
        for rel in include_files:
            full = os.path.join(project_dir, rel)
            if os.path.exists(full):
                zf.write(full, rel)
        for d in include_dirs:
            base = os.path.join(project_dir, d)
            if not os.path.isdir(base):
                continue
            for root, _, files in os.walk(base):
                for fn in files:
                    if fn.endswith(".pyc"):
                        continue
                    full = os.path.join(root, fn)
                    rel = os.path.relpath(full, project_dir)
                    zf.write(full, rel)

def copy_m5launcher_bin(source, target, env):
    build_dir = env.subst("$BUILD_DIR")
    project_dir = env.subst("$PROJECT_DIR")
    src_bin = os.path.join(build_dir, "firmware.bin")
    if not os.path.exists(src_bin):
        return

    version = read_app_version(project_dir)
    release_root = os.path.join(project_dir, "release")

    # Beta safety guard: NEVER touch release/latest/, release/Mini-QMX-ADV.bin, or release/v*/
    if "beta" in version.lower():
        if "ssb-tx-beta" in version.lower():
            beta_name = "ssb-tx-beta"
        elif "ssb-rx-beta" in version.lower():
            beta_name = "ssb-rx-beta"
        else:
            beta_name = f"beta-{version}"
        beta_dir = os.path.join(release_root, beta_name)
        os.makedirs(beta_dir, exist_ok=True)
        beta_bin = os.path.join(beta_dir, f"Mini-QMX-ADV_{beta_name}.bin")
        shutil.copy2(src_bin, beta_bin)

        size_bytes = os.path.getsize(beta_bin)
        size_kb = size_bytes / 1024.0
        digest = sha256_file(beta_bin)
        now_str = datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S")

        info_path = os.path.join(beta_dir, "build_info.txt")
        with open(info_path, "w", encoding="utf-8") as f:
            f.write(f"App      : Mini-QMX-ADV (BETA BUILD - release/latest untouched)\n")
            f.write(f"Version  : v{version}\n")
            f.write(f"Branch   : {beta_name}\n")
            f.write(f"Built    : {now_str}\n")
            f.write(f"Binary   : Mini-QMX-ADV_{beta_name}.bin\n")
            f.write(f"Size     : {size_bytes} bytes ({size_kb:.1f} KB)\n")
            f.write(f"SHA256   : {digest}\n")

        print("\n============================================================")
        print(f" Mini-QMX-ADV BETA Binary Ready!  (v{version})")
        print(f" Beta Bin  : {beta_bin}")
        print(f" BuildInfo : {info_path}")
        print(f" Size      : {size_kb:.1f} KB  |  SHA256: {digest[:16]}...")
        print(" NOTE: release/latest/ and release/v*/ were NOT modified!")
        print("============================================================\n")
        return

    ver_dir = os.path.join(release_root, f"v{version}")
    latest_dir = os.path.join(release_root, "latest")
    os.makedirs(ver_dir, exist_ok=True)
    os.makedirs(latest_dir, exist_ok=True)

    ver_bin = os.path.join(ver_dir, f"Mini-QMX-ADV_v{version}.bin")
    src_zip = os.path.join(ver_dir, f"src_v{version}.zip")
    latest_bin = os.path.join(latest_dir, "Mini-QMX-ADV.bin")
    root_bin = os.path.join(release_root, "Mini-QMX-ADV.bin")

    shutil.copy2(src_bin, ver_bin)
    shutil.copy2(src_bin, latest_bin)
    shutil.copy2(src_bin, root_bin)
    create_source_snapshot(project_dir, src_zip)

    size_bytes = os.path.getsize(ver_bin)
    size_kb = size_bytes / 1024.0
    digest = sha256_file(ver_bin)
    now_str = datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S")

    info_path = os.path.join(ver_dir, "build_info.txt")
    with open(info_path, "w", encoding="utf-8") as f:
        f.write(f"App      : Mini-QMX-ADV (QMX+ FT8/FT4/CW/WSPR/SSB for M5Stack Cardputer-Adv)\n")
        f.write(f"Version  : v{version}\n")
        f.write(f"Built    : {now_str}\n")
        f.write(f"Binary   : Mini-QMX-ADV_v{version}.bin\n")
        f.write(f"Snapshot : src_v{version}.zip\n")
        f.write(f"Size     : {size_bytes} bytes ({size_kb:.1f} KB)\n")
        f.write(f"SHA256   : {digest}\n")

    print("\n============================================================")
    print(f" Mini-QMX-ADV M5Launcher Binary Ready!  (v{version})")
    print(f" Versioned : {ver_bin}")
    print(f" SourceZip : {src_zip}")
    print(f" Latest    : {latest_bin}")
    print(f" Size      : {size_kb:.1f} KB  |  SHA256: {digest[:16]}...")
    print(" Copy to SD card -> /apps/Mini-QMX-ADV.bin")
    print("============================================================\n")

env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", copy_m5launcher_bin)

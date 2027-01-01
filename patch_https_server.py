"""
Patch fhessel/esp32_https_server pour Arduino-esp32 v2.x.

Le header `hwcrypto/sha.h` a été retiré dans ESP-IDF v4.x.
La fonction esp_sha() est maintenant exposée via `sha/sha_parallel_engine.h`.

Ce script s'exécute avant chaque build (extra_scripts = pre:patch_https_server.py).
Idempotent : ne fait rien si le patch est déjà appliqué.
"""

import os

Import("env")  # noqa: F821 — fourni par PlatformIO

PROJECT_DIR = env["PROJECT_DIR"]  # noqa: F821
TARGET = os.path.join(
    PROJECT_DIR, ".pio", "libdeps", env["PIOENV"],  # noqa: F821
    "esp32_https_server", "src", "HTTPConnection.hpp"
)

OLD = "#include <hwcrypto/sha.h>"
NEW = "#include <sha/sha_parallel_engine.h>"


def patch_hwcrypto_include():
    if not os.path.isfile(TARGET):
        return  # lib pas encore installée, rien à faire
    with open(TARGET, "r", encoding="utf-8") as f:
        content = f.read()
    if NEW in content:
        return  # déjà patché
    if OLD not in content:
        print(f"[patch] {TARGET}: include hwcrypto introuvable, skip")
        return
    with open(TARGET, "w", encoding="utf-8") as f:
        f.write(content.replace(OLD, NEW))
    print(f"[patch] {TARGET}: hwcrypto/sha.h -> sha/sha_parallel_engine.h")


patch_hwcrypto_include()

"""Fetch the pinned Espressif ESP32-S3 TTS library and Xiaole voice partition image."""

import hashlib
from pathlib import Path
import sys
from urllib.request import urlopen


COMMIT = "78a923d29a45e4e1433b909d3da12ab5b0f994fc"
BASE = "esp-tts/esp_tts_chinese"
MODEL = "esp_tts_voice_data_xiaole.dat"
FILES = {
    "LICENSE": ("LICENSE", "7d916fb00bc0742c47cafb0d0144b67f826d76779730b1cb8796045ea6ba1b9a"),
    MODEL: (f"{BASE}/{MODEL}", "e4aaadc1566b984e3ffc47f654ff52ed3fb8f5af420ffb187bd8a8741706d382"),
    "esp_tts.h": (f"{BASE}/include/esp_tts.h", "ef925074e8b8da7a7149a04f3a09cc14899a5415643a47a18dc80bbe270e3a4a"),
    "esp_tts_voice.h": (f"{BASE}/include/esp_tts_voice.h", "40496276b98bb25413d3abe015151806f40507ecf26b894e7558547a22eb496e"),
    "esp_tts_voice_template.h": (
        f"{BASE}/include/esp_tts_voice_template.h", "d3e6aebae238a76c55445de63ba93a5d592575e4c6bb5bd9969ddcdb1fcf3bcd"),
    "libesp_tts_chinese.a": (
        f"{BASE}/esp32s3/libesp_tts_chinese.a", "7034c1075a464ae355eb4452d267e27831ecb519bf4629b85464be03796819f3"),
    "libvoice_set_xiaole.a": (
        f"{BASE}/esp32s3/libvoice_set_xiaole.a", "3cf241ca026f7497fec3ea961e83a7e7ccdfc7fa5440811be5e71ebc964fb08e"),
}


def prepare(directory: Path) -> None:
    directory.mkdir(parents=True, exist_ok=True)
    for name, (source, expected) in FILES.items():
        destination = directory / name
        if destination.is_file() and hashlib.sha256(destination.read_bytes()).hexdigest() == expected:
            continue
        with urlopen(f"https://raw.githubusercontent.com/espressif/esp-sr/{COMMIT}/{source}", timeout=60) as response:
            data = response.read()
        if hashlib.sha256(data).hexdigest() != expected:
            raise RuntimeError(f"Unexpected SHA-256 for {name}")
        temporary = destination.with_suffix(destination.suffix + ".tmp")
        temporary.write_bytes(data)
        temporary.replace(destination)

    checksum = bytes.fromhex(FILES[MODEL][1])
    checksum_bytes = ", ".join(f"0x{byte:02x}" for byte in checksum)
    header = ("#pragma once\n\n"
              f"#define XIAOLE_MODEL_BYTES {(directory / MODEL).stat().st_size}\n"
              f"#define XIAOLE_MODEL_SHA256 {{ {checksum_bytes} }}\n")
    metadata = directory / "xiaole_model.h"
    if not metadata.exists() or metadata.read_text(encoding="ascii") != header:
        metadata.write_text(header, encoding="ascii")


if __name__ == "__main__":
    prepare(Path(sys.argv[1]))

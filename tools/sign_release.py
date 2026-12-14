"""Firma y arma un Release de Blue360 para el actualizador de la consola.

  python tools/sign_release.py keygen
      Crea la clave privada (una sola vez) en %LOCALAPPDATA%\\bt360\\release_key.pem
      y escribe manager/update_pubkey.h. GUARDA UNA COPIA DE LA CLAVE: sin ella no
      podras publicar actualizaciones para quienes ya instalaron Blue360.

  python tools/sign_release.py release "Novedad 1|Novedad 2"
      Lee build/bt360.xex y build/bt360_manager.xex (compilados con la version de
      manager/updater.h) y deja en build/release/ todo lo que hay que subir al Release
      vX.Y de GitHub: update.txt, update.sig, bt360.xex, default.xex y Blue360_vX.Y.zip.
      Tambien pone la version en docs/index.html (la pagina web): commitealo antes de publicar.
"""
import hashlib
import os
import re
import sys
import zipfile
from pathlib import Path

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives.asymmetric.utils import decode_dss_signature, encode_dss_signature

ROOT = Path(__file__).resolve().parent.parent
KEY = Path(os.environ.get("LOCALAPPDATA", str(Path.home()))) / "bt360" / "release_key.pem"
PUBH = ROOT / "manager" / "update_pubkey.h"
OUT = ROOT / "build" / "release"

LEEME = """Blue360 {v} - Bluetooth para Xbox 360

INSTALACION FACIL (necesitas DashLaunch):
1. Copia la carpeta Apps\\Blue360 a Hdd1:\\Apps\\Blue360.
2. Abre Blue360 desde Aurora o XeXMenu y pulsa A en "Instalar".
   La app copia el plugin y lo agrega a launch.ini por ti
   (tu launch.ini anterior queda como launch.ini.bak).
3. Reinicia la consola, conecta tu adaptador Bluetooth USB y busca tus dispositivos.

INSTALACION MANUAL (si prefieres hacerlo tu):
   Copia bt360.xex a Hdd1:\\bt360.xex y agregalo en launch.ini:
     [Plugins]
     plugin1 = Hdd:\\bt360.xex
   No cargues UsbdSecPatch ni hiddriver360: ya vienen incluidos en Blue360.

ADAPTADOR REALTEK RTL8761BU (p. ej. TP-Link UB600) QUE NO ENCUENTRA NADA:
   Antes de copiar, ejecuta Apps\\Blue360\\get_realtek_fw.bat en Windows: baja el
   firmware oficial de Realtek (linux-firmware) a Apps\\Blue360\\rtl_bt. Blue360 no
   incluye esos archivos por su licencia. Con otros adaptadores no hace falta.

AVISO (BETA): Blue360 esta en beta y puede tener fallos o, en casos raros,
congelar la consola. No quites el adaptador Bluetooth con un control conectado:
la consola se congela; apaga los controles antes de sacarlo.
Se ofrece "tal cual", sin garantia de ningun tipo: lo usas bajo tu propia
responsabilidad. Proyecto independiente, sin relacion con Microsoft.

Guia completa y reporte de errores: https://github.com/sebastian09781/Blue360
"""


def version():
    m = re.search(r'#define BLUE360_VERSION "([0-9.]+)"', (ROOT / "manager" / "updater.h").read_text(encoding="utf-8"))
    return m.group(1)


def keygen():
    if KEY.exists():
        key = serialization.load_pem_private_key(KEY.read_bytes(), None)
        print(f"Ya existe la clave: {KEY}")
    else:
        KEY.parent.mkdir(parents=True, exist_ok=True)
        key = ec.generate_private_key(ec.SECP256R1())
        KEY.write_bytes(key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                          serialization.NoEncryption()))
        print(f"Clave nueva: {KEY}  <- haz una copia de seguridad fuera de este PC")
    q = key.public_key().public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)
    body = ",\n    ".join(", ".join(f"0x{b:02X}" for b in q[i:i + 13]) for i in range(0, len(q), 13))
    PUBH.write_text(
        "/* Generado por tools/sign_release.py keygen: clave publica ECDSA P-256 que firma update.txt. */\n"
        "#ifndef BLUE360_UPDATE_PUBKEY_H\n#define BLUE360_UPDATE_PUBKEY_H\n"
        f"static const unsigned char g_updPubKey[65] = {{\n    {body}\n}};\n#endif\n", encoding="utf-8")
    print(f"Escrito {PUBH.relative_to(ROOT)}")


def sign_raw(key, data):
    r, s = decode_dss_signature(key.sign(data, ec.ECDSA(hashes.SHA256())))
    sig = r.to_bytes(32, "big") + s.to_bytes(32, "big")
    # self-check: the console verifies exactly this raw r||s form
    key.public_key().verify(encode_dss_signature(int.from_bytes(sig[:32], "big"), int.from_bytes(sig[32:], "big")),
                            data, ec.ECDSA(hashes.SHA256()))
    return sig


def bump_site(v):
    """docs/index.html (GitHub Pages) reads the latest release from the GitHub API when it loads; these four fixed
    strings are what shows if that call fails, and the version search engines index."""
    p = ROOT / "docs" / "index.html"
    html = p.read_bytes().decode("utf-8")
    html, n = re.subn(r'("softwareVersion":"|>v|Blue360_v)\d+\.\d+\.\d+', lambda m: m.group(1) + v, html)
    if n != 4:
        sys.exit(f"docs/index.html: esperaba 4 versiones y encontre {n}; revisa la pagina")
    p.write_bytes(html.encode("utf-8"))
    print(f"docs/index.html -> v{v} (commitealo junto con la version)")


def release(notes):
    v = version()
    bump_site(v)
    key = serialization.load_pem_private_key(KEY.read_bytes(), None)
    plugin = (ROOT / "build" / "bt360.xex").read_bytes()
    manager = (ROOT / "build" / "bt360_manager.xex").read_bytes()
    if "\n" in notes:
        sys.exit("Las notas van en una sola linea; separa las novedades con |")
    manifest = (f"version={v}\n"
                f"plugin {len(plugin)} {hashlib.sha256(plugin).hexdigest()}\n"
                f"manager {len(manager)} {hashlib.sha256(manager).hexdigest()}\n"
                f"notes={notes}\n").encode("utf-8")
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "update.txt").write_bytes(manifest)
    (OUT / "update.sig").write_bytes(sign_raw(key, manifest))
    (OUT / "bt360.xex").write_bytes(plugin)
    (OUT / "default.xex").write_bytes(manager)
    with zipfile.ZipFile(OUT / f"Blue360_v{v}.zip", "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("bt360.xex", plugin)
        z.writestr("Apps/Blue360/default.xex", manager)
        z.writestr("Apps/Blue360/bt360.xex", plugin)  # the app installs it by itself (manager/installer.c)
        z.write(ROOT / "tools" / "get_realtek_fw.bat", "Apps/Blue360/get_realtek_fw.bat")  # fills Apps/Blue360/rtl_bt
        z.writestr("LEEME.txt", LEEME.format(v=v).replace("\n", "\r\n"))
    print(f"Listo en {OUT.relative_to(ROOT)} (v{v}). Publicalo con:")
    print(f'  gh release create v{v} build/release/update.txt build/release/update.sig '
          f'build/release/bt360.xex build/release/default.xex build/release/Blue360_v{v}.zip '
          f'--title "Blue360 v{v}" --notes "{notes.replace("|", " / ")}"')


if __name__ == "__main__":
    if len(sys.argv) >= 2 and sys.argv[1] == "keygen":
        keygen()
    elif len(sys.argv) >= 3 and sys.argv[1] == "release":
        release(sys.argv[2])
    else:
        sys.exit(__doc__)

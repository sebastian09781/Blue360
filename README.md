<p align="center">
  <img src="assets/aurora/background.png" alt="Blue360 — Controles, audífonos Bluetooth y música MP3 para Xbox 360" width="840" />
</p>

<p align="center">
  <img src="assets/brand/blue360_lockup_horizontal.png" alt="Blue360" width="320" />
</p>

<p align="center">
  <a href="https://github.com/sebastian09781/Blue360/releases/latest"><img src="https://img.shields.io/badge/DESCARGAR_%C3%9ALTIMA_VERSI%C3%93N-ZIP_LISTO_PARA_CONSOLA-107c10?style=for-the-badge&logo=xbox&logoColor=white" alt="Descargar última versión de Blue360" /></a>
  &nbsp;
  <a href="https://sebastian09781.github.io/Blue360/"><img src="https://img.shields.io/badge/WEB_OFICIAL-GU%C3%8DA_Y_GALER%C3%8DA-24292f?style=for-the-badge" alt="Web oficial de Blue360" /></a>
</p>

<p align="center">
  <a href="https://github.com/sebastian09781/Blue360/releases/latest"><img src="https://img.shields.io/github/v/release/sebastian09781/Blue360?label=Versi%C3%B3n&style=flat-square&labelColor=30363d&color=4b6a88" alt="Versión" /></a>
  <a href="https://github.com/sebastian09781/Blue360/releases"><img src="https://img.shields.io/github/downloads/sebastian09781/Blue360/total?label=Descargas&style=flat-square&labelColor=30363d&color=107c10" alt="Descargas en vivo" /></a>
  <a href="https://github.com/sebastian09781/Blue360/stargazers"><img src="https://img.shields.io/github/stars/sebastian09781/Blue360?label=Estrellas&style=flat-square&labelColor=30363d&color=d99a00" alt="Estrellas" /></a>
  <img src="https://img.shields.io/badge/Xbox_360-RGH_%C2%B7_JTAG-5d7a45?style=flat-square&labelColor=30363d" alt="Xbox 360 RGH JTAG" />
  <a href="LICENSE.md"><img src="https://img.shields.io/badge/Licencia-MIT-57606a?style=flat-square&labelColor=30363d" alt="Licencia MIT" /></a>
</p>

<p align="center">
  <strong>Español</strong> · <a href="README.en.md">English</a>
</p>

# Blue360 — Dale Bluetooth y música en segundo plano a tu Xbox 360

Conecta tus **controles modernos** (Xbox One/Series, PS3, PS4, PS5, Switch Pro o USB), escucha el audio de tus juegos en **audífonos o parlantes Bluetooth** y reproduce **tu propia música MP3 mientras juegas**, controlándolo todo directo desde la **Guía Xbox**.

Solo necesitas un adaptador Bluetooth USB económico (como el clásico **CSR8510 A10**) y **Blue360 se encarga de instalarse solo**.

### Qué puedes hacer con Blue360

- 🎮 **Usa tus controles favoritos:** mandos Bluetooth (Xbox One/Series, PS3, PS4, PS5, Switch Pro) y controles USB por cable, hasta **4 jugadores**, con probador visual y remapeo de botones.
- 🎧 **Audio de tus juegos por Bluetooth:** conecta tus audífonos o parlante Bluetooth y escucha la consola sin cables (con reconexión automática al encender).
- 🎵 **Música MP3 en segundo plano:** elige una carpeta de MP3 en tu disco duro o USB con el **explorador visual de carpetas** y sigue escuchando tu música en Aurora y dentro de cualquier juego, con volumen independiente para música y juego.
- ⚡ **Todo en la Guía Xbox (Multimedia Blue360):** conecta o desconecta tus dispositivos en **1 clic**, empareja uno nuevo sin salir del juego y controla tu música y volúmenes desde la propia Guía.
- 🔄 **Se instala y se actualiza solo:** sin editar archivos a mano y con actualizaciones integradas desde la misma app.

<p align="center">
  <a href="https://sebastian09781.github.io/Blue360/"><img src="assets/web/web_desktop.jpg" alt="Web oficial de Blue360: guía de instalación, galería y descarga" width="840" /></a>
  <br />
  <sub>Web oficial con guía de instalación, galería y descarga: <a href="https://sebastian09781.github.io/Blue360/">sebastian09781.github.io/Blue360</a></sub>
</p>

> [!WARNING]
> **Blue360 está en beta.** Puede tener fallos y, en casos raros, congelar la consola. Caso conocido: **no desconectes el adaptador Bluetooth USB mientras haya un control conectado** (apaga primero el control). Se ofrece *"tal cual"*, sin garantía ([LICENSE](LICENSE.md)), y no tiene relación con Microsoft.

---

## Instalación en 3 pasos (sin tocar `launch.ini`)

No necesitas saber configurar DashLaunch ni editar archivos de texto: **la app instala el plugin automáticamente por ti**.

1. **Descarga y copia la carpeta:** baja `Blue360_vX.Y.zip` desde **[Releases](https://github.com/sebastian09781/Blue360/releases/latest)**, descomprímelo y copia la carpeta `Apps\Blue360\` a **`Hdd1:\Apps\Blue360\`** en tu Xbox 360 (por USB o FTP).
2. **Abre Blue360 y pulsa `A — Instalar`:** la app detecta que aún no está instalado, copia el plugin al disco duro, lo añade automáticamente a tu `launch.ini` (guardando una copia de seguridad `launch.ini.bak`) y desactiva parches duplicados que puedan chocar.
3. **Reinicia y sigue la guía de bienvenida:** al volver a abrir Blue360, un asistente interactivo en 3 pasos comprueba tu adaptador Bluetooth USB y te deja elegir tu carpeta de música al instante.

<details>
<summary><strong>¿Prefieres instalarlo a mano? (usuarios avanzados)</strong></summary>

1. Copia `bt360.xex` a la raíz del disco duro interno: **`Hdd1:\bt360.xex`**.
2. En `Hdd1:\launch.ini`, agrega el plugin en una ranura libre dentro de `[Plugins]`:
   ```ini
   [Plugins]
   plugin1 = Hdd:\bt360.xex
   ```
   > **Importante:** quita `UsbdSecPatch` y `hiddriver360` de `launch.ini` si los tenías (ya vienen integrados en Blue360).
3. Copia `Apps\Blue360\default.xex` a **`Hdd1:\Apps\Blue360\default.xex`** y reinicia la consola.

</details>

---

## Capturas de pantalla

| Guía Xbox · Multimedia Blue360 | Reproductor de música MP3 |
| :---: | :---: |
| ![Guía Xbox Multimedia Blue360](docs/screenshots/06_guia_multimedia.png) | ![Reproductor de música](docs/screenshots/08_musica.png) |

<details>
<summary><strong>📸 Ver más capturas (Volumen en la Guía, Explorador de carpetas, Bienvenida y Manager)</strong></summary>

| Volumen en la Guía | Explorador de carpetas | Guía de bienvenida |
| :---: | :---: | :---: |
| ![Volumen](docs/screenshots/07_guia_volumen.png) | ![Explorador](docs/screenshots/09_explorador_carpetas.png) | ![Bienvenida](docs/screenshots/10_bienvenida.png) |

| Menú principal | Dispositivos Bluetooth | Audio inalámbrico |
| :---: | :---: | :---: |
| ![Menú](docs/screenshots/01_menu.png) | ![Dispositivos](docs/screenshots/02_dispositivos.png) | ![Audio](docs/screenshots/03_audio.png) |

| Probador de control | Opciones y actualizaciones |
| :---: | :---: |
| ![Probador](docs/screenshots/04_probador.png) | ![Opciones](docs/screenshots/05_opciones.png) |

</details>

---

## Uso rápido en el día a día

- **Desde la Guía Xbox → Multimedia Blue360 (dashboard 17559):**
  - Pulsa **`A`** sobre tus audífonos o mando para conectar o desconectar en **1 clic** (ícono verde = conectado).
  - Usa **Emparejar dispositivo** para buscar y conectar un dispositivo nuevo sin salir del juego.
  - Controla tu música MP3 con la barra nativa (reproducir/pausa, anterior, detener, siguiente, aleatorio y volumen separado de música/juego).
- **Atajos rápidos con la Guía abierta:**
  - **Palanca derecha ↑ / ↓:** volumen de audífonos (**LT + palanca** = volumen del juego, **RT + palanca** = volumen de la música).
  - **Clic corto en R3:** pausar / reanudar música. **Mantener R3 (0,7 s):** silenciar / activar audio.
- **Apagar un control Bluetooth:** mantén presionado el botón **Guía / PS durante 2.5 s**.
- **Control original de PS3 (DualShock 3):** conéctalo por cable USB 2–3 segundos la primera vez, desconecta el cable y pulsa **PS**.
- **Idiomas:** Español, English y Português (en **Opciones → Idioma**).

---

## Qué necesitas y hardware probado

- **Consola:** Xbox 360 con **RGH / JTAG / ABadAvatar**, DashLaunch y Aurora (o XeXMenu). Probado en Xbox 360 Slim RGH (`2.0.17559.0`).
- **Adaptador Bluetooth USB:** el más probado es **CSR8510 A10 (Bluetooth 4.0)**.
- **Controles:** Xbox Wireless Controller (BLE), PS3 DualShock 3 (BT/USB), GameSir (USB / 2.4 GHz) y soporte en código para DualShock 4, DualSense y Switch Pro.
- **Audio:** Samsung Galaxy Buds Live y audífonos/parlantes Bluetooth genéricos.

### Adaptadores Realtek RTL8761BU (p. ej. TP-Link UB600)

Algunos adaptadores Realtek arrancan bien pero no encuentran ningún dispositivo hasta que reciben su firmware. Blue360 no incluye archivos de Realtek: descárgalos tú mismo del repositorio oficial **[linux-firmware](https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git/tree/rtl_bt)** (carpeta `rtl_bt`, licencia `LICENSES/LICENCE.rtlwifi_firmware.txt`):

- `rtl8761bu_fw.bin`
- `rtl8761bu_config.bin`

En Windows, `get_realtek_fw.bat` (en el zip, dentro de `Apps\Blue360`) descarga y verifica ambos archivos (más la licencia) en `Apps\Blue360\rtl_bt`: ejecútalo antes de copiar la carpeta a la consola.

Cópialos sin cambiar el nombre a **`Hdd1:\Apps\Blue360\rtl_bt\`** y reinicia la consola. El plugin carga el firmware al arrancar (unos 2 s; `bt360.log` muestra las líneas `RTK FW:`). Sin estos archivos, o con cualquier otro adaptador, Blue360 funciona igual que antes.

---

## Carátula y arte para Aurora

Incluye arte listo para **Aurora** en [`assets/aurora/`](assets/aurora/):

| Carátula completa (`1600×1067`) | Fondo de menú (`1280×720`) |
| :---: | :---: |
| ![Carátula Blue360](assets/aurora/cover_full_en.png) | ![Fondo Blue360](assets/aurora/background.png) |

<p align="center">
  <img src="assets/aurora/banner.png" alt="Banner Blue360" width="420" />
  &nbsp;&nbsp;&nbsp;
  <img src="assets/aurora/icon.png" alt="Ícono Blue360" width="105" />
</p>

---

<details>
<summary><strong>Preguntas frecuentes (FAQ) y envío de logs</strong></summary>

- **El control o los audífonos no aparecen al buscar:** asegúrate de que no estén conectados al teléfono y ponlos en modo emparejamiento justo antes de buscar. Arriba a la derecha debe decir *"Bluetooth listo"*.
- **Los audífonos no se reconectan solos:** revisa en **Opciones → Reconectar audífonos solos** que esté en **Sí**, y elige tus audífonos preferidos en **Audífonos al encender**.
- **Enviar un reporte:** puedes enviarlo directo desde **Ayuda → Reporte** en la app, o adjuntar `Hdd1:\bt360.log` en [Issues](https://github.com/sebastian09781/Blue360/issues) *(apaga primero los audífonos Bluetooth para que el log se guarde en disco)*.

</details>

<details>
<summary><strong>Compilar desde el código fuente (desarrolladores)</strong></summary>

Requiere **Microsoft Xbox 360 SDK (XEDK)** en Windows:

```bat
build.bat                      :: Compila el plugin  -> build\bt360.xex
manager\build_manager.bat      :: Compila el Manager -> build\bt360_manager.xex
```

</details>

---

## Créditos y licencias

- **Juan Sebastian Rodríguez Casas ([sebastian09781](https://github.com/sebastian09781))** — creador y mantenedor de **Blue360**.
- **[Tupapa2712 — BT360](https://github.com/Tupapa2712/bt360)** — proyecto base original.
- **[BlueKitchen BTstack](https://github.com/bluekitchen/btstack)** — pila Bluetooth (`third_party/btstack/LICENSE`, gratuita **solo para uso personal y no comercial**).
- **Bluedroid SBC** — códec de audio Bluetooth A2DP.
- **[lieff — minimp3](https://github.com/lieff/minimp3)** — decodificador MP3 (dominio público, CC0).
- **BlueRetro**, **[InvoxiPlayGames — UsbdSecPatch](https://github.com/InvoxiPlayGames/UsbdSecPatch)**, **[EinTim23 — hiddriver360](https://github.com/EinTim23/hiddriver360)**, **JoaoCarlosPereira/xbox360-bluetooth**, **Trinculo54/XB360_DASH**, **[Selawik](https://github.com/microsoft/Selawik)** (SIL OFL 1.1) y **Grumbel** (CC0).

Consulta **[LICENSE.md](LICENSE.md)** para el detalle completo de licencias. *Xbox y Xbox 360 son marcas registradas de Microsoft Corporation. Este proyecto no está afiliado ni respaldado por Microsoft.*

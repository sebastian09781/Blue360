# Próxima versión de Blue360 (lista de trabajo)

Actualizada: 2026-12-26, con los reportes hasta el 156. Nada de esto está programado todavía.
Estados: **[OK]** aprobado por Sebastián · **[?]** propuesto, falta decidir.

## Novedades

- **[OK] Batería y jugador en la Guía de Xbox, como los mandos originales.** Ícono de batería (4 niveles) y cuadrante del
  jugador iluminado. Llenar los datos de `XInputdGetDeviceStats` (kernel, ordinal 492) en `guard_call`, `src/bt360_xinput.c`:
  0x1C bytes = nivel 0-3, tipo 0, señal 3, clase 0x10000000, índice, 0, 0. Sin dato de batería o mando USB: tipo 4, señal 3,
  clase 0x20000000 (jugador sí, ícono no). Comparar con un mando original.
- **[OK] Aviso de batería baja.** Un solo aviso por conexión al bajar de 15 %. La batería ya se lee; falta el texto (ES/EN/PT).
- **[OK] Botones de los audífonos para la música.** Reproducir/pausar, siguiente y anterior en el reproductor de Blue360. Hoy
  `avrcp_target_event_handler` (`src/bt360_audio.c`) solo atiende volumen y silencio.
- **[OK] Apagar el mando tras 15 minutos sin uso,** como el original. Hoy no hay apagado por inactividad en el plugin.
  Ignorar el ruido de los sticks y no contar los mandos USB.

## Arreglos que salen de los reportes

- **[OK] Firmware Realtek RTL8761BU incluido en el plugin** (unos 44 KB, sin modificar y con su aviso de licencia). 9 reportes.
- **[OK] Clones atascados al iniciar:** reiniciar la configuración USB, máximo 3 intentos, y dejar de llenar el log. 4 reportes.
  Limitar también "handle not in connection list" (reportes 17, 19, 37, 144 y 152).
- **[OK] Dashboards anteriores al 17559:** avisar "desconecta y vuelve a conectar el adaptador". 6 reportes.
- **[OK] Reporte de mandos:** ignorar el byte de batería. 3 reportes.
- **[OK] Mandos BLE nuevos que no emparejan con clones CSR:** comparar v3.2.8 y v3.4.1 en consola. 3 reportes, causa sin confirmar.
- **[OK] Menú de la Guía que se desactiva solo:** hoy basta un corte en los 10 s tras abrir la Guía. Exigir dos seguidos.
  5 reportes, más la consola de Sebastián.
- **[?] Plugin que no carga: diagnóstico en el reporte.** 16 reportes (3 el 26 de diciembre: 153, 155 y 156, solo con
  `launch.ini` en USB). Causa desconocida: el reporte no trae log. Añadir si existe `Hdd1:\bt360.xex`, si cada `launch.ini`
  tiene la línea del plugin y la versión del kernel. Con `launch.ini` solo en USB también hay 16 reportes en que sí carga.

## De los pull requests abiertos en nuestro repo (nobodys-coder, 2026-12-26)

- **[?] PR 5: esperar la petición de nombre antes de conectar un mando clásico.** En RTL8761BU, conectar durante esa petición
  deja la conexión muerta hasta reiniciar el adaptador. El autor no ha visto actuar la espera en un log.
- **[?] PR 6: mandos de Switch con licencia (PowerA, "Lic3 Pro Controller").** Emparejar antes de abrir los canales HID.
  Probado por el autor en RGH con un UB600; el reporte 154 parece ser ese mando. Idea para ampliarlo: ante cualquier rechazo 0x6A de un mando,
  reintentar una vez con LEVEL_2 en vez de mirar el nombre (reportes 10, 11, 112 y 126 tienen ese rechazo; sin probar).
- **[?] PR 7: mapeo de botones, esperar a soltar.** Hoy el ajuste Nintendo se deshace solo si se aplica con el mismo mando.
  El autor no lo compiló ni probó.

## De otros proyectos (solo ideas, no copiar código)

- **[?] Congelamiento al sacar el adaptador con un mando conectado** (Blue360-Ultimate, rama `fix/h1-envio-diferido`).
  Hipótesis: `OnBulkOutComplete` y `OnControlComplete` reenvían dentro del propio error y se encadenan. Reenviar desde el hilo
  de trabajo. Es nuestro fallo H1 abierto en PRUEBAS.md; su autor no lo probó. Probar 10 veces en consola y descartarlo si congela.

## Para después (más trabajo o más riesgo)

- Apagar la consola manteniendo pulsado Guía en un mando Bluetooth (menú original). La función del sistema no está exportada.
- Batería de los audífonos en la Guía. Requiere el perfil de manos libres (HFP), que hoy no usamos.
- Más chips Realtek (8822B, 8821C, 8851B).
- Mandos Bluetooth en juegos de la Xbox original.

## Descartado por ahora

- Red y audio por USB, instalador de PC y modo nube: mucho trabajo y puede traer inestabilidad.

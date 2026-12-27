# Blue360 v3.4.2 (lista de trabajo)

Actualizada: 2026-12-26, con los reportes hasta el 156. Rama local `release/v3.4.2`, sin publicar.
Todo lo de abajo está programado y compila. Instalado el 2026-12-26 en la consola de Sebastián (17559, clon CSR 0A12:0001, mando Xbox BLE, Galaxy Buds Live).

## Novedades

- **Batería y jugador en la Guía de Xbox, como los mandos originales.** `fill_virtual_stats` en `src/bt360_xinput.c`.
  Empieza 60 s después de encender (ahí se instalan los guards). Sin dato de batería o mando USB: jugador sí, ícono no.
- **Aviso de batería baja.** Uno por conexión al bajar de 15 %, no mientras carga. Un 0 % se ignora: lo mandan los mandos sin medidor.
- **Apagado tras 15 minutos sin uso,** solo mandos Bluetooth. Un botón mantenido cuenta como uso; el ruido de los sticks no.
- **Botones de los audífonos para la música:** reproducir/pausar, parar, siguiente y anterior.
- **Firmware Realtek RTL8761BU dentro del plugin** (`third_party/realtek/`). Ya no se lee `rtl_bt` del disco y
  `get_realtek_fw.bat` se eliminó. 9 reportes.

## Arreglos

- **Adaptadores atascados al iniciar:** hasta 3 reinicios USB por arranque; desde el segundo se reinicia también la
  configuración (0 y luego 1). Los reportes 17 y 19 muestran que el adaptador manda eventos pero no atiende el Reset.
- **Log:** "Resend HCI Reset" y "handle not in connection list" ya no lo llenan.
- **Kernel distinto de 17559:** aviso "Desconecta y vuelve a conectar el adaptador" a los 45 s si no apareció ninguno. 6 reportes.
- **Congelamiento al sacar el adaptador (H1), hipótesis:** tras un error USB se reenvía desde el hilo de trabajo, no dentro
  del propio error. Si congela igual en las pruebas, la hipótesis queda descartada.
- **Reporte de mandos:** un byte que el descriptor marca como constante (la batería en PG-9118 y AT-9033) ya no cuenta como botón.
- **Reporte general:** añade `plugin_line` (qué launch.ini cargan el plugin), `plugin_file` y `kernel`. 16 reportes sin causa conocida.
- **Menú de la Guía:** se desactiva solo tras dos fallos seguidos, no uno.
- **PR 5, 6 y 7 de nobodys-coder,** integrados en la rama local. En GitHub siguen abiertos.

Descartado: reintentar con más seguridad ante el rechazo 0x6A. En el 126 el adaptador ya estaba desconectado, y en el 112 el
mando cerró durante el emparejamiento con ese nivel ya activo.

## Pruebas en consola antes de publicar

- [x] Arranca, adaptador listo a la primera, mando Xbox BLE conecta y responde (log).
- [ ] Mando clásico (DualShock, DualSense o Switch) conecta y responde.
- [x] (visto por Sebastián) Guía: batería y cuadrante del jugador de un mando Bluetooth junto a uno original (esperar 60 s tras encender).
- [ ] Guía con un mando USB por cable: jugador sí, ícono no. Con un mando apagado: qué muestra su cuadrante.
- [x] (visto por Sebastián) Audífonos: play/pausa, siguiente, anterior.
- [ ] Sacarse un audífono con la música parada no debe iniciarla.
- [ ] Mando quieto 15 minutos: se apaga. Jugando no se apaga.
- [ ] **CONGELO UNA VEZ, sin repetirse (2026-12-26, v3.4.2):** Desconectar un mando BLE desde el Manager. Despues, 3 de 3 desconexiones limpias con rastreo (consola_v3.4.2_190314).
  Falta repetir la secuencia que congelo: Guia, buscar, elegir kLPB5000Qi (lo rechaza, 0x09), abrir Blue360 desde la Guia, elegirlo otra vez (0x09) y desconectar el Xbox.
  Posible coincidencia: el PC intento leer el log por Neighborhood mas o menos a esa hora. No tocar la consola durante la prueba.
  Sin rastro en el log (sesion de las 18:3x en consola_v3.4.2_184107). Rastreo activo en la consola: Hdd1:\bt360_h1trace.txt, borrarlo al terminar.
- [ ] **PARECE RESUELTO, falta repetirlo sin rastreo** (repetido el 2026-12-26 con rastreo, consola_v3.4.2_190805: USB sano hasta el ultimo latido, sin USB REMOVE).
  Prueba instalada (plugin 168C5EE8...): 100 ms sin transferencias nuevas tras cualquier error USB. Si congela igual, los reenvios del plugin quedan descartados y la causa no esta en ellos.
  Resultado 1 (consola_quiet_191443, Xbox BLE conectado como J2, sin audio): sigue viva, USB REMOVE limpio y el mando reconecta. No concluyente: no hubo ningun error USB, asi que el silencio de 100 ms no llego a actuar.
  Resultado 2 (consola_quiet_191735, sin audio): 2 salidas mas con el mando conectado, limpias y sin error USB. Aparte, dos errores USB (274,7 s y 323,0 s) con la consola viva, pero el adaptador quedo mudo despues.
  Causa del mudo (kernel del SDK): un error en BULK/INT deja el canal detenido y el plugin nunca lo reactivaba. Arreglado con CLEAR_FEATURE + UsbdResetEndpoint (ord 892, buscado al arrancar); si falla 5 veces, reinicio USB. Plugin 375412A8..., sin probar en consola.
  Resultado 3 (consola_halt_193557, plugin 375412A8): 3 de 3 salidas con mando BLE y Buds sonando, las tres con errores USB previos, consola viva. El canal se reactivo solo en cada error.
  En esa sesion salieron dos fallos, corregidos en el plugin B6CFCE6F (sin probar):
  1) tras un rebote del adaptador, hids_host_connect fallaba con 0x0C y el mando quedaba enlazado sin responder: ahora se cierra el enlace y reconecta.
  2) adaptador atascado al arrancar (substate 5, 0c14): solo se pedia 1 reinicio USB de los 3 previstos. Ahora los 3 y luego aviso de reconectar. No se sabe si los reinicios extra lo reviven.
  Rastreo quitado de la consola. Falta: repetir la salida sin rastreo y 2 o 3 arranques en caliente.
  Plugin anterior en backups\plugin_v3.4.2_antes_de_quiet. Caso: sacar el adaptador con un mando conectado. No reenviar tras un error USB no lo arregla: no anunciarlo como corregido.
- [ ] Mando USB con vibracion o Switch por cable: el kernel del SDK escribe en +0x1C del bloque USB y pisaba el endpoint de salida (USB_TRB ya mide 0x20). Sin comprobar en el kernel 17559.
- [ ] Mandos BLE nuevos con clon CSR: comparar v3.2.8 y v3.4.2 (reportes 96, 104 y 113, causa sin confirmar).
- [ ] PR 7: cambiar el mapeo a Nintendo con el mismo mando que se está ajustando.
- [ ] Sin forma de probar aquí: Realtek RTL8761BU, adaptador atascado y kernel anterior a 17559.

## Para después (más trabajo o más riesgo)

- Apagar la consola manteniendo pulsado Guía en un mando Bluetooth. La función del sistema no está exportada.
- Batería de los audífonos en la Guía. Requiere el perfil de manos libres (HFP), que hoy no usamos.
- Más chips Realtek (8822B, 8821C, 8851B). Mandos Bluetooth en juegos de la Xbox original.

## Descartado por ahora

- Red y audio por USB, instalador de PC y modo nube: mucho trabajo y puede traer inestabilidad.

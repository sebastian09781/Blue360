# Blue360 v3.4.2 (lista de trabajo)

Actualizada: 2026-12-26, con los reportes hasta el 158. Rama local `release/v3.4.2`, sin publicar.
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

- **Adaptadores atascados al iniciar:** hasta 3 reinicios USB por arranque y, si no revive, aviso de reconectarlo; desde el segundo se reinicia también la
  configuración (0 y luego 1). Los reportes 17 y 19 muestran que el adaptador manda eventos pero no atiende el Reset.
- **Log:** "Resend HCI Reset" y "handle not in connection list" ya no lo llenan.
- **Kernel distinto de 17559:** aviso "Desconecta y vuelve a conectar el adaptador" a los 45 s si no apareció ninguno. 6 reportes.
- **Congelamiento al sacar el adaptador (H1):** tras un error USB no se manda nada durante 100 ms y luego se reactiva el canal
  detenido (CLEAR_FEATURE + `UsbdResetEndpoint`, ord 892 buscado al arrancar). No se ha vuelto a repetir, pero no se sabe cuál
  de los dos cambios lo evita. Anunciarlo como "mejorado", no como resuelto.
- **Adaptador mudo tras un error USB:** es el mismo arreglo; antes el canal quedaba detenido hasta reconectar el adaptador.
- **Mando USB con mandos Bluetooth ya conectados:** se puede enchufar en cualquier momento, sin reiniciar. Se quitó el bloqueo
  y su aviso (H2) porque el congelamiento ya no se reproduce.
- **Mando enlazado que no responde** tras sacar y poner el adaptador muy rápido: se cierra el enlace y reconecta solo.
- **Botones mal asignados, según los reportes de mandos** (con pruebas en `tools/hosttest`; sin probar en consola):
  - Xbox con firmware antiguo (150): se leía corrido un byte, así que sticks y botones salían mal. También su botón Guía.
  - Mandos Android sin descriptor (27, 88, 114: PG-SW022, "Gamepad", PG-9076): LT y RT se pulsaban a la vez y LB abría la Guía.
  - USB genérico DragonRise 0079:0006 (61): LB hacía de Y y Start de RT. A, B, X, Y salen de la base de SDL, no del reporte.
  - 8BitDo M30 (98): el botón Home no abría la Guía.
- **Desconectar un mando BLE con otro emparejado:** la pausa de 30 s no se cumplía porque la escucha seguía activa.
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
- [x] Mando quieto 15 minutos: se apaga y no vuelve solo (`consola_idle_*`). Falta ver que jugando no se apaga.
- [x] (visto por Sebastián) Tras apagarlo o desconectarlo desde el Manager, con otro mando BLE emparejado: a los 30 s la escucha se reinicia y vuelve con su botón.
- [ ] Desconectar un mando BLE desde el Manager: congeló una vez (v3.4.2, 2026-12-26) y no se ha repetido. Después, 3 de 3 limpias
  con rastreo (`consola_v3.4.2_190314`) y otra en `consola_final_195052`. Causa desconocida.
- [x] Sacar el adaptador con mando BLE y Buds sonando. Antes congelaba (`consola_v3.4.2_190805`). Con los arreglos USB, consola
  viva en las 3 salidas con rastreo (`consola_halt_193557`) y en las 2 que muestra el log sin rastreo (`consola_final_195052`).
- [x] El mando vuelve respondiendo tras un rebote del adaptador: el fallo 0x0C salió otra vez y reconectó solo en 7 s.
- [x] Reinicio de la consola sin tocar el adaptador: el clon CSR se atasca, un reinicio USB lo revive (listo unos 16 s después de
  detectarlo). El 2.º y 3.er reinicio no han hecho falta, así que siguen sin probar.
- [x] Mando USB genérico enchufado y quitado con el Xbox BLE activo: 3 veces en el log, entra como jugador y no congela.
- [x] (visto por Sebastián) Tras los arreglos de botones: el Xbox BLE actual sigue respondiendo bien (botones, gatillos, sticks y Guía).
- [ ] Reporte del USB genérico 0583:A000: según SDL usa otro orden de botones y no está en la lista.
- [ ] Lo mismo con un mando de PlayStation o Switch por cable.
- [ ] Repetir lo anterior con otro adaptador que no sea el clon CSR.
- [ ] Mando USB con vibracion o Switch por cable: el kernel del SDK escribe en +0x1C del bloque USB y pisaba el endpoint de salida (USB_TRB ya mide 0x20). Sin comprobar en el kernel 17559.
- [ ] Mandos BLE nuevos con clon CSR: comparar v3.2.8 y v3.4.2 (reportes 96, 104 y 113, causa sin confirmar).
- [ ] PR 7: cambiar el mapeo a Nintendo con el mismo mando que se está ajustando.
- [ ] Sin forma de probar aquí: Realtek RTL8761BU, adaptador atascado y kernel anterior a 17559.

## Para después (más trabajo o más riesgo)

- Apagar la consola manteniendo pulsado Guía en un mando Bluetooth. La función del sistema no está exportada.
- Batería de los audífonos en la Guía. Requiere el perfil de manos libres (HFP), que hoy no usamos.
- Más chips Realtek (8822B, 8821C, 8851B). Mandos Bluetooth en juegos de la Xbox original.

## Descartado por ahora

- Mandos en modo pantalla táctil (62 y 111): no envían botones, hay que encenderlos en otro modo. Steam Controller (20): usa un protocolo propio.

- Red y audio por USB, instalador de PC y modo nube: mucho trabajo y puede traer inestabilidad.

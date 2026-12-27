# Pruebas funcionales de Blue360

Cómo se prueba: tú haces la acción en la consola; yo leo el log (`.\tools\xbdm.ps1 log` o `follow`) y, si hace
falta, saco una captura (`.\tools\xbdm.ps1 shot`). Cada prueba queda ✅ pasó, ❌ falló (con lo que vimos) o ⏭️ no aplica.

**Dispositivos:**
- **Dongle:** CSR (VID 0A12).
- **Mandos:**
  - Original de Xbox 360 (referencia);
  - Xbox One (Bluetooth);
  - genérico Bluetooth;
  - genérico USB.
- **Audio:** Buds, JK1 genéricos, parlante genérico.

## 1. Base

| # | Prueba | Cómo | Qué reviso | Estado |
|---|---|---|---|---|
| 1.1 | El plugin carga al arrancar | Reinicio en frío con el dongle puesto | `USBD BOOT-GRAB` armado; dongle tomado; "Wi-Fi intacto" | ✅ dongle tomado a los 29 s, Wi-Fi intacto |
| 1.2 | Stack Bluetooth arriba | — | HCI inicializado; fabricante del chip; sin errores HCI | ✅ CSR8510 A10 (fabricante 0x000A), endpoints OK |
| 1.3 | El Manager abre y ve el plugin | Abrir Blue360 | Estado "adaptador listo", sin aviso de plugin faltante | ✅ "Bluetooth listo", 5 dispositivos guardados |
| 1.4 | Dongle desconectado y reconectado en caliente | Sacar y volver a meter el dongle | El stack se recupera sin reiniciar | ✅ Arreglado (contexto virtual clase 6): sacar y meter el dongle con un mando aparcado, sigue viva y el BT vuelve. Antes congelaba (H1) |

## 2. Mandos

| # | Prueba | Cómo | Qué reviso | Estado |
|---|---|---|---|---|
| 2.1 | Emparejar mando Xbox One | Modo emparejar en el Manager + botón de sync del mando | Conecta, nombre, jugador asignado, LED/aro | ✅ ya emparejado: reconectó solo por BLE en ~2 s, cifrado OK, Jugador 2, reportes OK (falta probar emparejar desde cero) |
| 2.2 | Emparejar mando genérico BT | Igual, con su combinación de emparejado | Conecta; el descriptor HID se entiende | ⚠️ "kLPB5000Qi" (BLE): conecta y los botones responden tras el arreglo (antes todo mando BLE se trataba como Xbox; ahora BLE con nombre desconocido usa el parser genérico por descriptor). Pero mantener un botón/stick cuenta como una sola pulsación; arreglo subido (ignorar reportes sin campos de mando) + log de IDs de reporte, falta probar |
| 2.3 | Mando genérico USB | Conectarlo a un puerto USB | Lo toma como jugador; no rompe el dongle | ✅ Sin mandos BT antes: "Generic HID (0583:A000)" por cable, Jugador 1, reportes OK (con guards 24/24). ✅ Desconectarlo ligado ya no congela (clase 6). ✅ Enchufarlo con un mando BT activo: entra como Jugador 2 y ya no congela (v3.4.2, 2026-12-26) |
| 2.4 | Convivir con el mando original | Original encendido + los demás | Los puertos no chocan (J1..J4 coherentes) | |
| 2.5 | Botones y ejes completos | Probador de control, cada mando | Todos los botones, gatillos analógicos, sticks, cruceta | |
| 2.6 | Botón Guía | Pulsar Guía en cada mando BT | Abre la Guía de Xbox | |
| 2.7 | Batería | Ver en el Manager | Porcentaje coherente | ✅ Xbox One por BLE: 100 % (falta probar los otros mandos) |
| 2.8 | Remapeo | Cambiar un botón y probarlo | El cambio aplica y se guarda | |
| 2.9 | Vibración | En un juego | Vibra (si el mando la soporta) | |

## 3. Reconexión

| # | Prueba | Cómo | Qué reviso | Estado |
|---|---|---|---|---|
| 3.1 | Apagar y prender el mando | Apagar el mando BT y volver a encenderlo | Reconecta solo, mismo jugador | |
| 3.2 | Tras reiniciar la consola | Reinicio con mandos emparejados | Reconectan sin emparejar de nuevo | |
| 3.3 | Entrar y salir de un juego | Abrir un juego y volver a Aurora | Siguen conectados | |
| 3.4 | Alejarse / perder señal | Alejar el mando hasta que se corte | Reconecta al volver | |

## 4. Audio

| # | Prueba | Cómo | Qué reviso | Estado |
|---|---|---|---|---|
| 4.1 | Emparejar Buds | Modo emparejar + Buds en modo pairing | A2DP abierto, códec, suena | |
| 4.2 | Emparejar JK1 | Igual | Igual | |
| 4.3 | Emparejar parlante | Igual | Igual | |
| 4.4 | Volumen desde la Guía | Subir/bajar volumen | Cambia el volumen real | |
| 4.5 | Audífonos preferidos | Elegir uno en Opciones | Conecta ese y no otro | |
| 4.6 | Audio + mando BT a la vez | Jugar con mando BT y audífonos | Sin cortes ni lag del mando | |
| 4.7 | Reconexión de audio | Apagar y prender los audífonos | Vuelven solos | |

## 5. Manager

| # | Prueba | Cómo | Qué reviso | Estado |
|---|---|---|---|---|
| 5.1 | Guía de bienvenida | Borrar `blue360_welcome.done` y abrir | Pasos correctos con el dongle real | |
| 5.2 | Buscar actualizaciones | Opciones → Actualizaciones | Responde sin colgarse | |
| 5.3 | Enviar reporte | Ayuda → Reporte | Llega al servidor (id nuevo) | |
| 5.4 | Idioma | Cambiar ES/EN/PT | Todos los textos cambian | |
| 5.5 | Log USB | Ayuda → log | Se ve y no se corta | |

## 6. En juego

| # | Prueba | Cómo | Qué reviso | Estado |
|---|---|---|---|---|
| 6.1 | Juego con mando BT | Un juego real, 10 min | Sin desconexiones ni input perdido | |
| 6.2 | Juego con 2 mandos | Multijugador local | Cada mando su jugador | |
| 6.3 | Juego con audio BT | Mismo juego con audífonos | Audio estable | |

## Hallazgos

(lo que falle va aquí, con el log y el arreglo)

### H2 - Congela al enchufar un mando USB con un mando BT aparcado (2.3)
bt360_20261204_142615.log: "kLPB5000Qi" se desconectó (Silent-Park J1, 199 s); al enchufar el mando genérico USB la consola se congeló sin ninguna línea más (ni USB MATCH). Una memoria USB en el mismo estado no congela.
Probablemente la misma raíz que H1: XAM cambia su lista de mandos (entra un mando USB / sale el "receptor") mientras nuestro contexto falso 0x10000005 está ligado.
Siguiente: probar el mando USB recién arrancada, sin ningún mando BT conectado antes.

### Hipótesis H1+H2 y prueba en curso
El código ya avisa que xboxkrnl trata el contexto de dispositivo como un puntero real a un dispositivo USB. Solo enganchamos XInputdReadState (ord 486). Si al entrar o salir un dispositivo de entrada XAM/kernel llama otra función XInputd con nuestro contexto falso, el kernel lo desreferencia y se congela todo.
Build con "H1 GUARD": engancha 24 exports XInputd del kernel (ordinales sacados de xboxkrnl.lib del XDK). Si reciben el contexto virtual, devuelven 0 sin llegar al kernel y lo registran una vez por función. Se instalan 60 s después del arranque (red de seguridad: si algo saliera mal, Aurora/FTP alcanza a arrancar). Interruptor: Hdd1:\bt360_noguard.txt.
Si el cuelgue desaparece y aparece "H1 GUARD: XInputd ord N recibio contexto virtual", queda confirmada la causa y la función.
Resultado 1 (live_h1.log 14:38:18): al enchufar el mando USB, "H1 GUARD: XInputd ord 485 recibio contexto virtual 0x10000005". Hipótesis CONFIRMADA: al entrar un mando, el sistema pide XInputdGetCapabilities a todos los contextos ligados, incluido el nuestro. Igual se congeló: el guard devolvía éxito sin llenar las capacidades (basura).
Siguiente build: para ord 485 llena capacidades de mando virtual (solo el prefijo tamaño XINPUT_CAPABILITIES).
Corrección (log en disco bt360_20261204_144342.log): el hit de ord 485 fue 1 ms después de armar los guards, ANTES del USB: el sistema la llama con nuestro contexto de forma rutinaria, así que no es la causa del cuelgue USB (devolver basura probablemente empeoró el mando genérico). Solo llegan reportes id 0x04: el problema de "mantener" no viene de reportes mezclados.
Quedaron SIN proteger por cortas: ord 494 (SetRingOfLight) y ord 790 (GetDevicePid, buena candidata al enchufar un mando). Nuevo build: si el export es un salto "b impl", protege el destino y registra las 4 primeras instrucciones si aún se omite.
Resultado (bt360_20261204_144816.log): 24/24 protegidas (494 y 790 eran saltos). Mando USB enchufado sin BT previo: sigue viva. Al ligarse el mando virtual, el sistema llama con nuestro contexto a ord 492 (GetDeviceStats), 485 (GetCapabilities) y 488 (Notify): todas bloqueadas. Ojo: no se repitió la condición de H2 (BT ligado antes del USB). Falta: BT conectado + enchufar USB, y H1 (sacar dongle con mando ligado).
Resultado (live_h1.log 14:52): mando USB (J1) + Xbox One BLE (J2, luego apagado con Guide -> aparcado). Al DESCONECTAR el mando USB: congelada, con guards 24/24 activos y sin ninguna línea "USB HID REMOVE" (que BtUsbHid_RemoveDevice imprime lo primero). Misma firma que H1.
Conclusión: los guards XInputd no lo arreglan. El cuelgue ocurre al SALIR un dispositivo de nuestro driver USB (dongle o mando USB) habiendo otro contexto virtual ligado, ANTES de que el kernel llame a nuestro RemoveDevice. Está en código de Microsoft (USBD/XInputd/XAM) que no vemos. Siguiente paso real: ingeniería inversa (volcar kernel + XAM por XBDM y analizar el camino de remove y XamUserBindDeviceCallback).
Nota: el CSR no conectó el Xbox One BLE mientras el genérico BLE estaba conectado (timeouts de 6 s): posible límite de 1 enlace LE a la vez.

### Causa raíz H1+H2 (RESUELTO por ingeniería inversa)
Volcado de xboxkrnl y xam por XBDM (`tools\xbdm_dump.py`), analizado con `tools\ppcdis.py`. XInputdGetCapabilities/ReadState NO usan el contexto como puntero: lo decodifican como `(clase << 28) | índice` y despachan por clase (1, 2, 3, 5; el resto -> 0xC0000001). La clase 1 son los mandos inalámbricos propios de la consola, con índice < 4. Nuestro 0x10000005 se hacía pasar por "mando inalámbrico n.º 5", y al salir cualquier dispositivo USB el sistema se colgaba.
Arreglo: contexto virtual en clase 6 (0x60000005..), que el kernel rechaza sin indexar nada. Prueba A/B (bt360_20261204_151340.log + live_h1.log 15:12-15:14):
- XAM liga la clase 6 sin problema (mando USB genérico -> Jugador 2).
- Desconectar el mando USB con el slot ligado: sigue viva (antes congelaba siempre).
- Sacar el dongle con el slot en Silent-Park: sigue viva; al reconectarlo, el Bluetooth volvió y el mando BT conectó.
- Ese arranque el dongle no respondió a HCI Reset (reenvíos sin fin) hasta sacarlo y meterlo: queda colgado tras los congelamientos previos; sin relación con el contexto.
Clase 6 queda fija en el código (`BT_VIRTUAL_CTX_BASE`).

### H1 con mando ACTIVO (v3.3.0, abierto)
bt360_20261205_234743.log: Xbox One BLE conectado como J1 (ctx 0x60000005, guards 5/5), sacar el dongle -> congelada, sin "USB REMOVE". En la misma sesión, sacar/meter el dongle sin mandos fue limpio. La prueba A/B de clase 6 solo cubrió el slot aparcado, no el activo.
A/B con el plugin 3.2.8 (build\bt360_console_backup_20261205_233138.xex, sin las líneas "COMPAT: inquiry mode" de PR #1): también congela. No es regresión de 3.3.0: es el caso que la clase 6 nunca cubrió. Sigue abierto (ingeniería inversa del remove del receptor E0/01/01 con un contexto virtual activo).
Traza (Hdd1:\bt360_h1trace.txt: log a disco en cada pasada + latido cada 250 ms, bt360_20261206_001158.log): último latido normal (USB listo, sin errores, XAM leyendo el mando a 120 Hz) y luego nada: ni error USB, ni "USB REMOVE", ni desmontaje. La consola muere en menos de 250 ms, antes de cualquier callback nuestro.
Sin ligar a XAM (Hdd1:\bt360_h1_noxam.txt, interruptor temporal ya quitado del código): el Xbox One conectado por BLE pero sin contexto virtual, sacar el dongle -> también congela (bt360_20261206_002442.log: "H1 TEST" a 86707 ms, batería BAS a 91228 ms, xamReads=0, último latido normal a 108629 ms y nada más). No es el contexto virtual: basta un enlace Bluetooth activo con tráfico al sacar el adaptador. Pendiente: probar con audífonos (A2DP) para ver si vale para cualquier enlace.
Estado para 3.3.0 (beta): limitación conocida en notas y README ("apaga los mandos antes de sacarlo").
Efecto secundario conocido: tras el congelamiento el CSR8510 no responde a HCI Reset. Desde 3.3.0 el plugin lo reinicia por USB a los 15 s y vuelve solo (bt360_20261205_234851.log, 64500 ms).

### H2 - Congela al enchufar un mando USB con un mando BT ligado (ya no se reproduce en v3.4.2, causa sin aislar)
Bisección con interruptores (bt360_20261204_155806 / 160622 y siguientes), siempre con el Xbox One ligado (ctx 0x60000005):
- El plugin no reclama el mando USB (MatchDevice FALSE): sigue viva.
- Lo reclama pero no lo liga a XAM: congela.
- Lo reclama y lo rechaza en AddDevice sin tocarlo: congela.
- Reclamar el dongle con un slot ligado (H1 A/B): no congela. Es propio de reclamar un dispositivo HID (clase 03).
Causa dentro del kernel (USBD ofrece el dispositivo en 0x800D9730 y llama AddDevice en 0x800D6FA8), sin aislar.
Protección: con algún slot ligado en XAM, MatchDevice no reclama mandos USB HID y avisa "Control USB no disponible: conéctalo antes que los Bluetooth". Probado: sigue viva y el aviso sale una vez (bt360_20261204_162234.log).
Límite: los slots quedan ligados (Silent-Park), así que tras conectar un mando BT el USB no se toma hasta reiniciar.

**2026-12-26, v3.4.2:** se quitó la protección y ya no congela. Con el Xbox BLE activo se enchufó el Generic HID (0583:A000) 3 veces en el log (223, 380 y 444 s de un mismo arranque; `consola_h2_*` y `consola_h2rep_*`): entró como jugador y respondió; quitarlo y sacar el adaptador también fue limpio. No se sabe qué cambio lo evita (candidatos: USB_TRB de 0x20 bytes, becd389; pausa y reactivación tras errores USB). Solo probado con ese mando y en la consola 17559. Si vuelve, la protección está en c876736.

### Límite del CSR8510: 1 enlace BLE
LE Create Connection responde 0x09 (Connection Limit Exceeded) con un mando BLE conectado. Ahora el plugin deja de reintentar y avisa una vez; reintenta cuando se libera el enlace. Probado con Xbox One + kLPB5000Qi. Los guards XInputd se mantienen: XAM sigue llamando 485/487/488/492 con nuestro contexto y así recibe éxito y capacidades válidas.

### H1 - Consola fuera de la red tras sacar/meter el dongle (1.4)
Con el Manager abierto, sacar el dongle 5 s y volver a meterlo: la consola deja de responder a ping, XBDM y FTP. Se congeló (confirmado en la tele). El log en disco no alcanzó a guardar nada del momento.
En un 2.º intento, recién arrancada y sin mandos conectados, el ciclo fue limpio. Diferencias del 1.er intento: 37 min encendida, un mando Xbox BLE se había conectado y desconectado, escaneos BLE rechazados (0x0C) y el Manager abierto por XBDM.
3.er intento (reproducido): mando Xbox One BLE conectado, apagado con Guide sostenido, ~5 s después sacar el dongle -> congelada.
Patrón en el log (bt360_20261204_132538.log): los 3 arranques que terminaron congelados (líneas 15389, 21577, 28224) acaban en `BTSTACK_EVENT_NR_CONNECTIONS_CHANGED 0` justo después de una desconexión iniciada por la consola (Guide sostenido o Manager; en 21577 eran los Buds), sin ninguna línea después, ni siquiera `USB REMOVE`.
Sacar el dongle con un slot en Silent-Park no basta: las líneas 577, 2088 y 6475 lo hicieron sin problema (fuera de esa ventana).
Aislado: el Guide sostenido solo NO congela (2 veces: la consola sigue viva, a los 30 s vuelve la escucha pasiva y el mando reconecta reutilizando el slot Silent-Park). Un intento con cable USB conectado se congeló después de los 30 s sin dejar rastro en el log.
Siguiente: Guide sostenido, esperar > 40 s y sacar el dongle; luego lo mismo dentro de los 30 s.
Con trazas H1 (bt360_20261204_134531.log): tras "H1: desconexion por consola (cid=1 bat=1 slot=0)" y la escucha pasiva a los 30 s, al sacar el dongle NO aparece ni "BT360: Dongle retirado" (el worker lo guarda al instante). El cuelgue ocurre antes de que el worker se entere: en el callback USB de remove (DPC) o dentro del USBD/kernel. XBDM también muere, así que es un cuelgue total.
Desconectando desde el Manager (sin Guide) también se congela: el Guide queda descartado. La causa es la desconexión iniciada por la consola.
Siguiente hipótesis: tras esa desconexión queda una transferencia USB (EP0 o BULK OUT) sin completar, y al cerrar los endpoints en el remove se cuelga. Traza nueva "H1 USB: ... atascado" (una vez por segundo, solo si cambia).
Resultado (bt360_20261204_135540.log): ninguna transferencia atascada tras la desconexión (solo un parpadeo de 1 s al arrancar). Hipótesis descartada.
Duda: los "remove OK con slot aparcado" (líneas 577, 2088, 6475) son de builds viejos. Falta confirmar con el build actual que una desconexión hecha por el mando (sacarle las pilas) y luego sacar el dongle no congela.
Resultado (bt360_20261204_135844.log): SÍ congela. "BLE: Mando desconectado" (por el mando), slot en Silent-Park, y al sacar el dongle nada más en el log.
Conclusión actual: congela sacar el dongle cuando hay un slot XInput en Silent-Park (mando que estuvo conectado y se fue), sin importar quién desconectó. Sin slot aparcado, el remove es limpio.
Hipótesis: XAM reacciona al cambio USB, revisa sus mandos ligados y tropieza con el contexto virtual aparcado (0x10000005). Prueba: con slot aparcado, meter/sacar una memoria USB (no tocar el dongle). Resultado: sigue viva. No es XAM con cualquier cambio USB: es el remove del dongle.
Idea: un slot aparcado sigue ligado a XAM, que llama al hook de ReadState (toma g_padLock) sin parar; sin slot aparcado XAM no lo llama. Si algo en el remove del dongle deja un lock tomado o gira en DISPATCH, XAM se queda girando y cae todo (XBDM incluido). Para verlo hace falta el espejo en vivo: se agregó "LIVE MIRROR (XBDM): activo/apagado" al arranque y el listener ahora se reconecta solo.
Resultado (logs\live_h1.log): el espejo en vivo SÍ funciona (líneas en tiempo real). Tras la desconexión (14:04:36) no llega nada más, ni siquiera "USB REMOVE", que BtRemoveDevice imprime lo primero. Indicio (no prueba: XBDM podría no alcanzar a enviarla) de que nuestro callback de remove ni se llama: el cuelgue estaría en el kernel/XAM procesando la salida del dongle.
Hipótesis: el dongle es clase USB E0/01/01, la misma del receptor inalámbrico oficial. Al salir, XAM/XInputd soltaría los mandos ligados y llamaría funciones de XInputd que no enganchamos con nuestro contexto falso 0x10000005 -> lo desreferencia -> cuelgue (misma familia que el "unbind congela en 17559" del comentario de Silent-Park). La memoria USB (clase 08) no dispara eso.
Sacar el dongle con el mando conectado y activo (sin aparcar): también congela, y tampoco llega "USB REMOVE" por el espejo en vivo.
Estado H1: congela sacar el dongle siempre que haya un mando virtual ligado a XAM (activo o aparcado) desde que arrancó la consola. Sin ningún mando ligado, el remove es limpio. Causa probable: el kernel/XAM al soltar mandos del "receptor" que sale, con nuestro contexto falso. Arreglo: requiere ingeniería inversa de XAM (pendiente).
Nota: el ping no sirve para saber si la consola está viva (falla aunque XBDM responda); usar el puerto 730.
Nota: el espejo DbgPrint (bt360_live.flag) no mostró líneas del plugin en XBDM; pendiente revisar por qué.

#ifndef BT360_MANAGER_LANG_H
#define BT360_MANAGER_LANG_H

/*
 * Blue360 Manager strings: Spanish (Latin America), English, Portuguese (Brazil).
 * One X-macro list keeps the enum and the 3-column table in sync.
 * Rows that are indexed with an offset (S_IN_0 + i, S_ROOT_LBL_0 + i, ...) must stay contiguous.
 */
#define BT360_STRINGS(X) \
    /* --- Header / shared --- */ \
    X(S_HDR_BT_READY,     "Bluetooth listo", "Bluetooth ready", "Bluetooth pronto") \
    X(S_HDR_NO_ADAPTER,   "Sin adaptador Bluetooth", "No Bluetooth adapter", "Sem adaptador Bluetooth") \
    X(S_HDR_SEARCHING,    "Buscando dispositivos...  %u s", "Searching for devices...  %u s", "Procurando dispositivos...  %u s") \
    X(S_HDR_CONNECTING,   "Conectando a %.20s...", "Connecting to %.20s...", "Conectando a %.20s...") \
    X(S_HDR_SWITCHING,    "Cambiando de audífonos...", "Switching headset...", "Trocando de fone...") \
    X(S_CONNECTED,        "Conectado", "Connected", "Conectado") \
    X(S_NO_ADAPTER_SHORT, "Sin adaptador", "No adapter", "Sem adaptador") \
    X(S_NONE,             "Ninguno", "None", "Nenhum") \
    X(S_SELECT,           "Seleccionar", "Select", "Selecionar") \
    X(S_EXIT,             "Salir", "Exit", "Sair") \
    X(S_BACK,             "Atrás", "Back", "Voltar") \
    X(S_CANCEL,           "Cancelar", "Cancel", "Cancelar") \
    X(S_CHANGE,           "Cambiar", "Change", "Alterar") \
    X(S_YES,              "SÍ", "YES", "SIM") \
    X(S_NO,               "NO", "NO", "NÃO") \
    X(S_DEVICE,           "Dispositivo", "Device", "Dispositivo") \
    X(S_KIND_AUDIO,       "Audífonos", "Headset", "Fone de ouvido") \
    X(S_KIND_PAD,         "Control", "Controller", "Controle") \
    /* --- Root --- */ \
    X(S_TITLE_ROOT,       "Configuración de Bluetooth", "Bluetooth Settings", "Configurações de Bluetooth") \
    X(S_ROOT_LBL_0,       "Dispositivos Bluetooth", "Bluetooth Devices", "Dispositivos Bluetooth") \
    X(S_ROOT_LBL_1,       "Audio inalámbrico", "Wireless Audio", "Áudio sem fio") \
    X(S_ROOT_LBL_2,       "Música", "Music", "Música") \
    X(S_ROOT_LBL_3,       "Controles conectados", "Connected Controllers", "Controles conectados") \
    X(S_ROOT_LBL_4,       "Asignación de botones", "Button Mapping", "Mapeamento de botões") \
    X(S_ROOT_LBL_5,       "Probador de control", "Controller Test", "Teste do controle") \
    X(S_ROOT_LBL_6,       "Ayuda y reportes", "Help and reports", "Ajuda e relatórios") \
    X(S_ROOT_LBL_7,       "Opciones", "Options", "Opções") \
    X(S_ROOT_DESC_0,      "Busca, conecta u olvida tus controles y\naudífonos Bluetooth.", "Search, connect or forget your Bluetooth\ncontrollers and headsets.", "Procure, conecte ou esqueça seus controles\ne fones Bluetooth.") \
    X(S_ROOT_DESC_1,      "Ajusta el volumen, silencia o prueba el sonido\nde tus audífonos.", "Adjust the volume, mute or test the sound\nof your headset.", "Ajuste o volume, silencie ou teste o som\ndo seu fone.") \
    X(S_ROOT_DESC_2,      "Tus MP3 del disco duro o de una USB en los\naudífonos, también con la app cerrada.", "Your MP3s from the hard drive or a USB drive\non your headset, even with the app closed.", "Suas MP3 do disco rígido ou de um pendrive\nno fone, mesmo com o app fechado.") \
    X(S_ROOT_DESC_3,      "Mira qué controles están conectados, su batería\ny prueba la vibración.", "See which controllers are connected, their\nbattery, and test vibration.", "Veja quais controles estão conectados, a\nbateria e teste a vibração.") \
    X(S_ROOT_DESC_4,      "Cambia qué hace cada botón o ajusta la\nsensibilidad de las palancas.", "Change what each button does or adjust\nthe stick sensitivity.", "Altere a função de cada botão ou ajuste a\nsensibilidade das alavancas.") \
    X(S_ROOT_DESC_5,      "Prueba cada botón, gatillo y palanca para\ncomprobar que tu control funciona bien.", "Test every button, trigger and stick to\nmake sure your controller works.", "Teste cada botão, gatilho e alavanca para\nconferir se o controle funciona bem.") \
    X(S_ROOT_DESC_6,      "¿Algo no funciona? Envíanos tu control o un\nreporte en un minuto y lo arreglamos en la\npróxima versión.", "Something not working? Send us your controller\nor a report in a minute and we fix it in the\nnext version.", "Algo não funciona? Envie seu controle ou um\nrelatório em um minuto e corrigimos na\npróxima versão.") \
    X(S_ROOT_DESC_7,      "Idioma, sonidos del menú, audífonos al\nencender y actualizaciones.", "Language, menu sounds, headphones at\nstartup and updates.", "Idioma, sons do menu, fones ao ligar\ne atualizações.") \
    X(S_ROOT_HINT_PAD,    "¿Un botón de tu control no responde?\nEnvíanoslo desde Ayuda y reportes.", "A button on your controller not responding?\nSend it to us from Help and reports.", "Um botão do seu controle não responde?\nEnvie para nós em Ajuda e relatórios.") \
    X(S_ROOT_HINT_ADAPTER, "Tu adaptador no inicia. Desconéctalo y\nreconéctalo; si sigue, envía un reporte.", "Your adapter won't start. Unplug it, plug\nit back in; if it persists, send a report.", "Seu adaptador não inicia. Desconecte-o e\nreconecte; se continuar, envie um relatório.") \
    X(S_ROOT_STATUS,      "Estado actual", "Current status", "Status atual") \
    X(S_ROOT_BT_FMT,      "Bluetooth: %s", "Bluetooth: %s", "Bluetooth: %s") \
    X(S_ROOT_PADS_FMT,    "Controles conectados: %d de 4", "Controllers connected: %d of 4", "Controles conectados: %d de 4") \
    X(S_ROOT_AUDIO_FMT,   "Audífonos: %.22s", "Headset: %.22s", "Fone: %.22s") \
    X(S_ROOT_TIP,         "Consejo: abre la Guía Xbox y mueve la palanca\nderecha para subir o bajar el volumen.", "Tip: open the Xbox Guide and move the right\nstick to turn the volume up or down.", "Dica: abra o Guia Xbox e mova a alavanca\ndireita para aumentar ou diminuir o volume.") \
    X(S_EXIT_TITLE,       "¿Salir de Configuración de Bluetooth?", "Exit Bluetooth Settings?", "Sair das Configurações de Bluetooth?") \
    X(S_EXIT_BODY,        "Los controles y audífonos conectados seguirán\nfuncionando en segundo plano.", "Connected controllers and headsets keep\nworking in the background.", "Os controles e fones conectados continuam\nfuncionando em segundo plano.") \
    X(S_EXIT_YES,         "Sí, salir", "Yes, exit", "Sim, sair") \
    /* --- Devices --- */ \
    X(S_SCAN_STRIP,       "Buscando dispositivos cercanos...", "Searching for nearby devices...", "Procurando dispositivos próximos...") \
    X(S_SCAN_LEFT_FMT,    "%u s  •  %lu nuevos", "%u s  •  %lu new", "%u s  •  %lu novos") \
    X(S_SCAN_PROMPT,      "Presiona X para buscar dispositivos nuevos", "Press X to search for new devices", "Pressione X para procurar novos dispositivos") \
    X(S_DEV_COUNT_FMT,    "Dispositivos: %lu", "Devices: %lu", "Dispositivos: %lu") \
    X(S_EMPTY_TITLE,      "No hay dispositivos en la lista", "No devices yet", "Nenhum dispositivo na lista") \
    X(S_EMPTY_SUB,        "Pon tu control o audífonos en modo de emparejamiento y presiona X", "Put your controller or headset in pairing mode and press X", "Coloque o controle ou fone no modo de pareamento e pressione X") \
    X(S_TAG_CONNECTED,    "CONECTADO", "CONNECTED", "CONECTADO") \
    X(S_TAG_SAVED,        "GUARDADO", "SAVED", "SALVO") \
    X(S_TAG_NEW,          "NUEVO", "NEW", "NOVO") \
    X(S_TAG_CONNECTING,   "CONECTANDO", "CONNECTING", "CONECTANDO") \
    X(S_TAG_FAILED,       "SIN RESPUESTA", "NO RESPONSE", "SEM RESPOSTA") \
    X(S_BATT_FMT,         "%u%% de batería  •  %s", "%u%% battery  •  %s", "%u%% de bateria  •  %s") \
    X(S_SIGNAL_FMT,       "%s  •  Señal %s", "%s  •  %s signal", "%s  •  Sinal %s") \
    X(S_SIG_STRONG,       "fuerte", "strong", "forte") \
    X(S_SIG_MED,          "media", "medium", "médio") \
    X(S_SIG_WEAK,         "débil", "weak", "fraco") \
    X(S_SAVED,            "Guardado", "Saved", "Salvo") \
    X(S_RESOLVING,        "Buscando nombre...", "Getting name...", "Obtendo nome...") \
    X(S_CONNECTING_FMT,   "Conectando...  %lu s", "Connecting...  %lu s", "Conectando...  %lu s") \
    X(S_FAIL_HINT_SAVED,  "No respondió. Revisa que esté encendido y cerca.", "No response. Make sure it is on and nearby.", "Sem resposta. Verifique se está ligado e por perto.") \
    X(S_FAIL_HINT_NEW,    "No respondió. Ponlo en modo de emparejamiento e intenta de nuevo.", "No response. Put it in pairing mode and try again.", "Sem resposta. Coloque no modo de pareamento e tente de novo.") \
    X(S_CONN_OK_FMT,      "%.24s conectado", "%.24s connected", "%.24s conectado") \
    X(S_CONN_FAIL,        "No se pudo conectar", "Could not connect", "Não foi possível conectar") \
    X(S_FORGET_TITLE,     "¿Olvidar este dispositivo?", "Forget this device?", "Esquecer este dispositivo?") \
    X(S_FORGET_BODY,      "Se borrará de la memoria y ya no se reconectará\nautomáticamente.", "It will be removed and will no longer\nreconnect automatically.", "Ele será removido e não vai mais se\nreconectar automaticamente.") \
    X(S_FORGET_YES,       "Sí, olvidar", "Yes, forget", "Sim, esquecer") \
    X(S_CONNECT,          "Conectar", "Connect", "Conectar") \
    X(S_DISCONNECT,       "Desconectar", "Disconnect", "Desconectar") \
    X(S_SEARCH,           "Buscar", "Search", "Procurar") \
    X(S_STOP,             "Detener", "Stop", "Parar") \
    X(S_FORGET,           "Olvidar", "Forget", "Esquecer") \
    X(S_T_SCAN_STOP,      "Búsqueda detenida", "Search stopped", "Busca interrompida") \
    X(S_T_SCAN_START,     "Buscando dispositivos (35 s)...", "Searching for devices (35 s)...", "Procurando dispositivos (35 s)...") \
    X(S_T_AUDIO_OFF,      "Audífonos desconectados", "Headset disconnected", "Fone desconectado") \
    X(S_T_DEV_OFF,        "Dispositivo desconectado", "Device disconnected", "Dispositivo desconectado") \
    X(S_T_CONN_AUDIO,     "Conectando audífonos...", "Connecting headset...", "Conectando fone...") \
    X(S_T_CONN_PAD,       "Conectando control...", "Connecting controller...", "Conectando controle...") \
    X(S_T_FORGOTTEN,      "Dispositivo olvidado", "Device forgotten", "Dispositivo esquecido") \
    /* --- Audio --- */ \
    X(S_VOLUME,           "Volumen", "Volume", "Volume") \
    X(S_AUD_ROW_MUTE,     "Silenciar audio", "Mute audio", "Silenciar áudio") \
    X(S_AUD_ROW_GAME,     "Sonido de juegos y menús", "Game and menu sound", "Som de jogos e menus") \
    X(S_AUD_ROW_TEST,     "Melodía de prueba", "Test melody", "Melodia de teste") \
    X(S_AUD_ROW_DISC,     "Desconectar audífonos", "Disconnect headset", "Desconectar fone") \
    X(S_FOLDER,           "Carpeta", "Folder", "Pasta") \
    X(S_PAUSE,            "Pausa", "Pause", "Pausa") \
    X(S_TRACK,            "Canción", "Song", "Música") \
    X(S_MUS_NOW,          "REPRODUCIENDO", "NOW PLAYING", "TOCANDO") \
    X(S_MUS_PAUSED,       "EN PAUSA", "PAUSED", "PAUSADO") \
    X(S_MUS_IDLE,         "Nada sonando", "Nothing playing", "Nada tocando") \
    X(S_MUS_IDLE_HINT,    "Pulsa A para reproducir %.60s", "Press A to play %.60s", "Aperte A para tocar %.60s") \
    X(S_MUS_POS_FMT,      "%.40s  •  %lu de %lu", "%.40s  •  %lu of %lu", "%.40s  •  %lu de %lu") \
    X(S_MUS_VOL_FMT,      "Música %lu%%", "Music %lu%%", "Música %lu%%") \
    X(S_MUS_HEADSET_FMT,  "Audífonos %u%%", "Headset %u%%", "Fone %u%%") \
    X(S_MUS_NO_HEADSET,   "Sin audífonos", "No headset", "Sem fone") \
    X(S_MUS_GAME_FMT,     "Juego %lu%%", "Game %lu%%", "Jogo %lu%%") \
    X(S_GAME,             "Juego", "Game", "Jogo") \
    X(S_UP_DOWN,          "Arr / Abj", "Up / Down", "Cima / Baixo") \
    X(S_MUS_GUIDE_HINT,   "En la Guía Xbox, mantén LT (juego) o RT (música) y mueve la palanca derecha arriba o abajo", "In the Xbox Guide, hold LT (game) or RT (music) and move the right stick up or down", "No Guia Xbox, segure LT (jogo) ou RT (música) e mova a alavanca direita para cima ou para baixo") \
    X(S_MUS_SHUFFLE_ON,   "ALEATORIO", "SHUFFLE", "ALEATÓRIO") \
    X(S_SHUFFLE,          "Aleatorio", "Shuffle", "Aleatório") \
    X(S_MUSIC_KB_TITLE,   "Carpeta de música", "Music folder", "Pasta de música") \
    X(S_MUSIC_KB_DESC,    "Escribe la ruta, por ejemplo Hdd1:\\Music o Usb0:\\Music", "Type the path, for example Hdd1:\\Music or Usb0:\\Music", "Digite o caminho, por exemplo Hdd1:\\Music ou Usb0:\\Music") \
    X(S_T_MUSIC_PLAY,     "Buscando canciones...", "Looking for songs...", "Procurando músicas...") \
    X(S_T_MUSIC_SAVED,    "Carpeta de música guardada", "Music folder saved", "Pasta de música salva") \
    X(S_T_MUSIC_OLD,      "Actualiza el plugin para usar la música", "Update the plugin to use music", "Atualize o plugin para usar a música") \
    X(S_ON,               "Activado", "On", "Ativado") \
    X(S_OFF,              "Apagado", "Off", "Desativado") \
    X(S_PLAYING,          "Sonando", "Playing", "Tocando") \
    X(S_PLAY,             "Reproducir", "Play", "Tocar") \
    X(S_ST_IDLE,          "Sin conexión", "Not connected", "Sem conexão") \
    X(S_ST_CONNECTING,    "Conectando...", "Connecting...", "Conectando...") \
    X(S_ST_STREAMING,     "Reproduciendo", "Playing", "Reproduzindo") \
    X(S_NO_HEADSET,       "Sin audífonos", "No headset", "Sem fone") \
    X(S_VOL_FMT,          "Volumen: %u%% %s", "Volume: %u%% %s", "Volume: %u%% %s") \
    X(S_MUTED_PAREN,      "(Silenciado)", "(Muted)", "(Mudo)") \
    X(S_AUD_DESC_0,       "Usa Izquierda y Derecha para ajustar qué tan\nfuerte suenan tus audífonos. Oirás un tono corto\nen cada paso.", "Use Left and Right to set how loud your\nheadset plays. You will hear a short tone\nat each step.", "Use Esquerda e Direita para ajustar o volume\ndo seu fone. Você ouvirá um tom curto\na cada passo.") \
    X(S_AUD_DESC_1,       "Silencia o reactiva el sonido sin\ndesconectar los audífonos.", "Mute or unmute the sound without\ndisconnecting the headset.", "Silencie ou reative o som sem\ndesconectar o fone.") \
    X(S_AUD_DESC_2,       "Envía el sonido de los juegos y del menú\nde la consola a tus audífonos.", "Sends game and console menu sound\nto your headset.", "Envia o som dos jogos e do menu do\nconsole para o seu fone.") \
    X(S_AUD_DESC_3,       "Reproduce una melodía corta: primero suena\na la izquierda, luego a la derecha y al\nfinal en ambos lados.", "Plays a short melody: first on the left,\nthen on the right, and finally on\nboth sides.", "Toca uma melodia curta: primeiro à\nesquerda, depois à direita e por fim\nnos dois lados.") \
    X(S_AUD_DESC_4,       "Desconecta los audífonos. Puedes volver a\nconectarlos desde Dispositivos Bluetooth.", "Disconnects the headset. You can connect\nit again from Bluetooth Devices.", "Desconecta o fone. Você pode conectá-lo\nde novo em Dispositivos Bluetooth.") \
    X(S_SHORTCUTS_TITLE,  "Atajos en cualquier juego", "Shortcuts in any game", "Atalhos em qualquer jogo") \
    X(S_SHORTCUTS_BODY,   "Abre la Guía Xbox y usa:\n• Palanca derecha arriba/abajo: volumen\n• Presionar palanca derecha: silenciar\n• Palanca derecha a los lados: otra canción\n• Mantener presionada la palanca: pausa", "Open the Xbox Guide and use:\n• Right stick up/down: volume\n• Press right stick: mute\n• Right stick left/right: change song\n• Hold the right stick down: pause", "Abra o Guia Xbox e use:\n• Alavanca direita cima/baixo: volume\n• Pressionar alavanca direita: silenciar\n• Alavanca direita para os lados: outra música\n• Segurar a alavanca pressionada: pausa") \
    X(S_LEFT_RIGHT,       "Izq / Der", "Left / Right", "Esq / Dir") \
    X(S_T_MELODY,         "Melodía: izquierda, derecha y ambos", "Melody: left, right, then both", "Melodia: esquerda, direita e ambos") \
    /* --- Controllers --- */ \
    X(S_PLAYER_FMT,       "Jugador %d", "Player %d", "Jogador %d") \
    X(S_PLAYER_NAME_FMT,  "Jugador %d  •  %.28s", "Player %d  •  %.28s", "Jogador %d  •  %.28s") \
    X(S_WIRELESS_PAD,     "Control inalámbrico", "Wireless controller", "Controle sem fio") \
    X(S_CUSTOM_BTNS,      "Botones personalizados", "Custom buttons", "Botões personalizados") \
    X(S_NORMAL_BTNS,      "Botones normales", "Default buttons", "Botões padrão") \
    X(S_WIRED,            "Por cable", "Wired", "Com fio") \
    X(S_WIRELESS,         "Inalámbrico", "Wireless", "Sem fio") \
    X(S_NO_PAD,           "Sin control conectado", "No controller connected", "Nenhum controle conectado") \
    X(S_TAG_CABLE,        "Cable", "Wired", "Cabo") \
    X(S_AVAILABLE,        "Disponible", "Available", "Disponível") \
    X(S_PADS_HINT,        "A: probar vibración  •  X: probar botones  •  Y: enviarnos tu mando si un botón no funciona", "A: test vibration  •  X: test buttons  •  Y: send us your controller if a button does not work", "A: testar vibração  •  X: testar botões  •  Y: enviar seu controle se um botão não funciona") \
    X(S_TEST_RUMBLE,      "Probar vibración", "Test vibration", "Testar vibração") \
    X(S_TEST_BUTTONS,     "Probar botones", "Test buttons", "Testar botões") \
    X(S_T_RUMBLE,         "Vibración de prueba enviada", "Test vibration sent", "Vibração de teste enviada") \
    X(S_NO_PAD_PORT,      "No hay control en este puerto", "No controller on this port", "Nenhum controle nesta porta") \
    /* --- Button mapping --- */ \
    X(S_PORT_LTRT,        "Puerto (LT/RT):", "Port (LT/RT):", "Porta (LT/RT):") \
    X(S_IN_0,             "Cruceta arriba", "D-pad up", "Direcional cima") \
    X(S_IN_1,             "Cruceta abajo", "D-pad down", "Direcional baixo") \
    X(S_IN_2,             "Cruceta izquierda", "D-pad left", "Direcional esquerda") \
    X(S_IN_3,             "Cruceta derecha", "D-pad right", "Direcional direita") \
    X(S_IN_4,             "START", "START", "START") \
    X(S_IN_5,             "BACK", "BACK", "BACK") \
    X(S_IN_6,             "Palanca izquierda (clic)", "Left stick (click)", "Alavanca esquerda (clique)") \
    X(S_IN_7,             "Palanca derecha (clic)", "Right stick (click)", "Alavanca direita (clique)") \
    X(S_IN_8,             "LB", "LB", "LB") \
    X(S_IN_9,             "RB", "RB", "RB") \
    X(S_IN_10,            "Botón A", "A button", "Botão A") \
    X(S_IN_11,            "Botón B", "B button", "Botão B") \
    X(S_IN_12,            "Botón X", "X button", "Botão X") \
    X(S_IN_13,            "Botón Y", "Y button", "Botão Y") \
    X(S_IN_14,            "Gatillo LT", "LT trigger", "Gatilho LT") \
    X(S_IN_15,            "Gatillo RT", "RT trigger", "Gatilho RT") \
    X(S_IN_16,            "Botón Guía Xbox", "Xbox Guide button", "Botão Guia Xbox") \
    X(S_DISABLED,         "Desactivado", "Disabled", "Desativado") \
    X(S_ORIGINAL,         "Original", "Original", "Original") \
    X(S_DEADZONE,         "Zona muerta", "Dead zone", "Zona morta") \
    X(S_FLAG_0,           "Intercambiar palancas (izq. ↔ der.)", "Swap sticks (left ↔ right)", "Trocar alavancas (esq. ↔ dir.)") \
    X(S_FLAG_1,           "Invertir palanca izq. horizontal", "Invert left stick horizontal", "Inverter alavanca esq. horizontal") \
    X(S_FLAG_2,           "Invertir palanca izq. vertical", "Invert left stick vertical", "Inverter alavanca esq. vertical") \
    X(S_FLAG_3,           "Invertir palanca der. horizontal", "Invert right stick horizontal", "Inverter alavanca dir. horizontal") \
    X(S_FLAG_4,           "Invertir palanca der. vertical", "Invert right stick vertical", "Inverter alavanca dir. vertical") \
    X(S_PRESET_0,         "Normal (Xbox)", "Standard (Xbox)", "Padrão (Xbox)") \
    X(S_PRESET_1,         "Estilo Nintendo (A↔B, X↔Y)", "Nintendo style (A↔B, X↔Y)", "Estilo Nintendo (A↔B, X↔Y)") \
    X(S_PRESET_2,         "Invertir gatillos (LB↔LT, RB↔RT)", "Swap triggers (LB↔LT, RB↔RT)", "Trocar gatilhos (LB↔LT, RB↔RT)") \
    X(S_QUICK_CFG,        "CONFIGURACIÓN RÁPIDA [X]", "QUICK SETUP [X]", "CONFIGURAÇÃO RÁPIDA [X]") \
    X(S_GENERIC_Q,        "¿Control genérico? Presiona LB:", "Generic controller? Press LB:", "Controle genérico? Pressione LB:") \
    X(S_WIZARD_DESC,      "Inicia el asistente paso a paso para\nasignar todos los botones de una vez.", "Starts the step-by-step assistant to\nmap every button in one go.", "Inicia o assistente passo a passo para\nmapear todos os botões de uma vez.") \
    X(S_REMAP_HELP,       "• A: cambiar solo el botón elegido\n• START: guardar cambios\n• Y: volver a los botones normales", "• A: change only the selected button\n• START: save changes\n• Y: restore default buttons", "• A: alterar só o botão escolhido\n• START: salvar alterações\n• Y: voltar aos botões padrão") \
    X(S_WIZ_TITLE_FMT,    "Asistente de botones  (%d de %d)", "Button assistant  (%d of %d)", "Assistente de botões  (%d de %d)") \
    X(S_WIZ_PROMPT,       "Presiona en tu control el botón que quieras usar como:", "On your controller, press the button to use as:", "No seu controle, pressione o botão para usar como:") \
    X(S_WIZ_LISTEN_FMT,   "Escuchando el control del Jugador %d...", "Listening to Player %d's controller...", "Ouvindo o controle do Jogador %d...") \
    X(S_WIZ_KEYS,         "START: omitir este botón    •    BACK: cancelar", "START: skip this button    •    BACK: cancel", "START: pular este botão    •    BACK: cancelar") \
    X(S_CAPTURE_TITLE,    "Esperando botón...", "Waiting for a button...", "Aguardando botão...") \
    X(S_CAPTURE_FMT,      "Presiona el botón o gatillo en el Jugador %d para \"%s\"", "Press the button or trigger on Player %d for \"%s\"", "Pressione o botão ou gatilho no Jogador %d para \"%s\"") \
    X(S_ASSISTANT,        "Asistente", "Assistant", "Assistente") \
    X(S_SAVE,             "Guardar", "Save", "Salvar") \
    X(S_DEFAULT,          "Normal", "Default", "Padrão") \
    X(S_T_WIZ_CANCEL,     "Asistente cancelado", "Assistant canceled", "Assistente cancelado") \
    X(S_T_WIZ_DONE,       "¡Control configurado y guardado!", "Controller set up and saved!", "Controle configurado e salvo!") \
    X(S_T_CAP_CANCEL,     "Captura cancelada", "Capture canceled", "Captura cancelada") \
    X(S_T_CAPTURED,       "¡Botón asignado!", "Button assigned!", "Botão atribuído!") \
    X(S_T_CONNECT_FIRST,  "Conecta primero tu control Bluetooth", "Connect your Bluetooth controller first", "Conecte seu controle Bluetooth primeiro") \
    X(S_T_PRESET,         "Configuración rápida aplicada", "Quick setup applied", "Configuração rápida aplicada") \
    X(S_T_NEED_PAD,       "Conecta un control en este puerto", "Connect a controller on this port", "Conecte um controle nesta porta") \
    X(S_T_SAVED,          "Cambios guardados", "Changes saved", "Alterações salvas") \
    X(S_T_RESET,          "Botones restablecidos", "Buttons restored", "Botões restaurados") \
    /* --- Controller test --- */ \
    X(S_TESTER_ANY,       "Usa cualquier control conectado", "Use any connected controller", "Use qualquer controle conectado") \
    X(S_ACTIVE_PAD,       "Control activo", "Active controller", "Controle ativo") \
    X(S_TESTER_HINT,      "Toca cualquier botón, gatillo o palanca: se ilumina en el control.", "Press any button, trigger or stick: it lights up on the controller.", "Toque qualquer botão, gatilho ou alavanca: ele acende no controle.") \
    X(S_TESTER_EXIT,      "Mantén presionado B (1.5 s) para salir del probador", "Hold B (1.5 s) to leave the test", "Segure B (1,5 s) para sair do teste") \
    X(S_HOLD_BACK,        "Mantener (1.5 s) para volver", "Hold (1.5 s) to go back", "Segure (1,5 s) para voltar") \
    X(S_LEFT_STICK,       "Palanca izquierda", "Left stick", "Alavanca esquerda") \
    X(S_RIGHT_STICK,      "Palanca derecha", "Right stick", "Alavanca direita") \
    /* --- Options --- */ \
    X(S_OPT_SFX,          "Sonidos del menú", "Menu sounds", "Sons do menu") \
    X(S_OPT_ON,           "Activados", "On", "Ativados") \
    X(S_OPT_OFF,          "Silencio", "Off", "Desativados") \
    X(S_OPT_LANG,         "Idioma", "Language", "Idioma") \
    X(S_LANG_AUTO,        "Automático", "Automatic", "Automático") \
    X(S_OPT_SHORTCUTS,    "Atajos con la Guía Xbox", "Xbox Guide shortcuts", "Atalhos do Guia Xbox") \
    X(S_OPT_ABOUT,        "Acerca de y créditos", "About and credits", "Sobre e créditos") \
    X(S_OPT_QUIT,         "Salir al menú principal", "Return to dashboard", "Voltar ao menu principal") \
    X(S_OPT_LOG,          "Copiar registro de errores a USB", "Copy error log to USB", "Copiar registro de erros para USB") \
    X(S_OPT_LOG_DESC,     "Conecta una memoria USB y pulsa A. Se guarda\ncomo blue360_registro.txt. Súbelo en\ngithub.com/sebastian09781/Blue360 > Issues\ny cuenta qué pasó, para que podamos corregirlo.", "Plug in a USB drive and press A. It is saved\nas blue360_registro.txt. Upload it at\ngithub.com/sebastian09781/Blue360 > Issues\nand tell us what happened so we can fix it.", "Conecte um pendrive e pressione A. Ele é salvo\ncomo blue360_registro.txt. Envie em\ngithub.com/sebastian09781/Blue360 > Issues\ne conte o que aconteceu para podermos corrigir.") \
    X(S_OPT_REPORT,       "Enviar reporte de problema", "Send problem report", "Enviar relatório de problema") \
    X(S_OPT_REPORT_DESC,  "Si tu adaptador o mando no funciona, pulsa A\npara enviarnos el registro por internet.\nSin USB ni cuenta de GitHub: con eso\nlo corregimos en una próxima versión.", "If your adapter or controller does not work,\npress A to send us the log over the internet.\nNo USB drive or GitHub account needed: we\nuse it to fix it in a future version.", "Se seu adaptador ou controle não funciona,\npressione A para nos enviar o registro pela\ninternet. Sem pendrive nem conta no GitHub:\nusamos isso para corrigir numa próxima versão.") \
    X(S_REP_CONSENT,      "Se enviará a Blue360: la versión, el modelo del\nadaptador Bluetooth y el final del registro.\nNo se envían nombres de dispositivos ni\ndirecciones completas. ¿Enviar ahora?", "This sends Blue360 the version, the Bluetooth\nadapter model and the end of the log.\nDevice names and full addresses are not\nsent. Send now?", "Será enviado ao Blue360: a versão, o modelo do\nadaptador Bluetooth e o final do registro.\nNomes de dispositivos e endereços completos\nnão são enviados. Enviar agora?") \
    X(S_REP_SEND,         "Enviar", "Send", "Enviar") \
    X(S_REP_SENDING,      "Enviando reporte", "Sending report", "Enviando relatório") \
    X(S_REP_SENT_FMT,     "¡Gracias! Reporte enviado.\nSu número es #%s: menciónalo si\nnos escribes en GitHub.", "Thank you! Report sent.\nIts number is #%s: mention it if\nyou write to us on GitHub.", "Obrigado! Relatório enviado.\nO número é #%s: mencione-o se\nnos escrever no GitHub.") \
    X(S_REP_FAIL,         "No se pudo enviar. Revisa que la consola\ntenga internet e inténtalo de nuevo, o usa\n\"Copiar registro de errores a USB\".", "Could not send it. Check that the console\nis online and try again, or use\n\"Copy error log to USB\".", "Não foi possível enviar. Verifique se o console\ntem internet e tente de novo, ou use\n\"Copiar registro de erros para USB\".") \
    X(S_OPT_REPORT_SHORT, "Enviar reporte", "Send report", "Enviar relatório") \
    X(S_SNAP_SHORT,       "Enviar mando", "Send controller", "Enviar controle") \
    X(S_SNAP_TITLE_FMT,   "Enviar mi mando  (%d de %d)", "Send my controller  (%d of %d)", "Enviar meu controle  (%d de %d)") \
    X(S_SNAP_INTRO,       "Vamos a registrar qué envía tu mando con cada\nbotón para darle mejor soporte (por ejemplo,\nque su botón de inicio funcione como Guía).\nSuelta todo y pulsa A para empezar.", "We will record what your controller sends for\neach button so we can support it better (for\nexample, make its home button work as Guide).\nRelease everything and press A to start.", "Vamos registrar o que seu controle envia em\ncada botão para dar melhor suporte (por exemplo,\nfazer o botão home funcionar como Guia).\nSolte tudo e pressione A para começar.") \
    X(S_SNAP_RELEASE,     "Suelta todos los botones y los sticks...", "Release all buttons and sticks...", "Solte todos os botões e analógicos...") \
    X(S_SNAP_PRESS,       "Pulsa y mantén en ese mando:", "Press and hold on that controller:", "Pressione e segure nesse controle:") \
    X(S_SNAP_SKIP_FMT,    "Si tu mando no tiene este botón, espera %u s", "If your controller lacks this button, wait %u s", "Se o controle não tem este botão, espere %u s") \
    X(S_SNAP_LS_X,        "Stick izquierdo a la derecha", "Left stick to the right", "Analógico esquerdo para a direita") \
    X(S_SNAP_LS_Y,        "Stick izquierdo hacia abajo", "Left stick down", "Analógico esquerdo para baixo") \
    X(S_SNAP_RS_X,        "Stick derecho a la derecha", "Right stick to the right", "Analógico direito para a direita") \
    X(S_SNAP_RS_Y,        "Stick derecho hacia abajo", "Right stick down", "Analógico direito para baixo") \
    X(S_SNAP_DONE_FMT,    "Listo: %d de %d botones detectados.\nSe enviará el nombre del mando, su descriptor\nHID y lo que cambia con cada botón. La\ndirección Bluetooth se oculta. ¿Enviar?", "Done: %d of %d buttons detected.\nThis sends the controller name, its HID\ndescriptor and what changes with each button.\nThe Bluetooth address is hidden. Send?", "Pronto: %d de %d botões detectados.\nSerá enviado o nome do controle, seu descritor\nHID e o que muda em cada botão. O endereço\nBluetooth fica oculto. Enviar?") \
    X(S_SNAP_RESTART,     "Reinicia la consola para usar esta función", "Restart the console to use this feature", "Reinicie o console para usar esta função") \
    X(S_OPT_PADCAP,       "Un botón de mi control no funciona", "A button on my controller doesn't work", "Um botão do meu controle não funciona") \
    X(S_OPT_PADCAP_DESC,  "Pulsa A y presiona cada botón cuando te lo\npidamos (1 minuto). Nos llega cómo funciona\ntu control y lo mapeamos bien en la próxima\nversión, también su botón de inicio como Guía.", "Press A and press each button when we ask\n(1 minute). We get how your controller works\nand map it properly in the next version,\nincluding its home button as Guide.", "Pressione A e aperte cada botão quando\npedirmos (1 minuto). Recebemos como o seu\ncontrole funciona e o mapeamos na próxima\nversão, incluindo o botão home como Guia.") \
    X(S_OPT_OTHER,        "Otro problema (adaptador, audio)", "Another problem (adapter, audio)", "Outro problema (adaptador, áudio)") \
    X(S_PADCAP_PICK,      "Elige tu control y pulsa Y", "Pick your controller and press Y", "Escolha seu controle e pressione Y") \
    X(S_PADS_GENERIC,     "Este control aún no tiene perfil en Blue360.\nSi un botón no responde, pulsa Y y envíanoslo (1 minuto).", "This controller has no Blue360 profile yet.\nIf a button does not respond, press Y and send it to us (1 minute).", "Este controle ainda não tem perfil no Blue360.\nSe um botão não responde, pressione Y e envie para nós (1 minuto).") \
    X(S_OPT_GUIDE_DESC,   "Vuelve a abrir la guía del primer inicio para comprobar la instalación y probar tu adaptador Bluetooth.", "Open the first-start guide again to check the installation and test your Bluetooth adapter.", "Abra de novo o guia do primeiro início para verificar a instalação e testar seu adaptador Bluetooth.") \
    X(S_WIZ_TITLE,        "Bienvenido a Blue360", "Welcome to Blue360", "Bem-vindo ao Blue360") \
    X(S_WIZ_WELCOME,      "¡Hola! Gracias por instalar Blue360. Con él puedes usar mandos y audífonos Bluetooth en tu Xbox 360, además de escuchar música MP3.\n\nEn tres pasos rápidos comprobaremos el plugin, tu adaptador y tu carpeta de música.", "Hi! Thanks for installing Blue360. It lets you use Bluetooth controllers and headphones on your Xbox 360, plus play MP3 music.\n\nIn three quick steps we will check the plugin, your adapter, and your music folder.", "Olá! Obrigado por instalar o Blue360. Com ele você usa controles e fones Bluetooth no seu Xbox 360 e ouve músicas MP3.\n\nEm três passos rápidos verificaremos o plugin, o adaptador e sua pasta de música.") \
    X(S_WIZ_STEP1,        "Plugin instalado", "Plugin installed", "Plugin instalado") \
    X(S_WIZ_STEP2,        "Adaptador Bluetooth", "Bluetooth adapter", "Adaptador Bluetooth") \
    X(S_WIZ_STEP3,        "Carpeta de música (opcional)", "Music folder (optional)", "Pasta de música (opcional)") \
    X(S_WIZ_MUSIC_TITLE,  "¿Quieres escuchar música MP3?", "Want to play MP3 music?", "Quer ouvir músicas MP3?") \
    X(S_WIZ_MUSIC_FMT,    "Carpeta actual: %s\n\nElige dónde guardas tus canciones MP3 (disco duro o USB) para escucharlas mientras juegas y controlarlas desde la Guía Xbox.", "Current folder: %s\n\nPick where you keep your MP3 songs (HDD or USB) to listen while playing and control playback from the Xbox Guide.", "Pasta atual: %s\n\nEscolha onde guarda seus MP3 (HD ou USB) para ouvir enquanto joga e controlar pelo Guia Xbox.") \
    X(S_WIZ_CHOOSE,       "Elegir carpeta", "Choose folder", "Escolher pasta") \
    X(S_WIZ_HELLO,        "Primeros pasos", "Getting started", "Primeiros passos") \
    X(S_WIZ_START,        "Empezar", "Start", "Começar") \
    X(S_WIZ_SKIP,         "Omitir", "Skip", "Pular") \
    X(S_WIZ_DONE,         "Listo", "Done", "Pronto") \
    X(S_WIZ_RETRY,        "Reintentar", "Retry", "Tentar de novo") \
    X(S_WIZ_GUIDE,        "Guía de bienvenida", "Welcome guide", "Guia de boas-vindas") \
    X(S_WIZ_NOPLUGIN,     "No encontramos el plugin bt360.xex junto a la app. Sigue la guía de instalación en github.com/sebastian09781/Blue360", "We could not find the bt360.xex plugin next to the app. Follow the install guide at github.com/sebastian09781/Blue360", "Não encontramos o plugin bt360.xex junto ao app. Siga o guia de instalação em github.com/sebastian09781/Blue360") \
    X(S_WIZ_DONGLE_TITLE, "Conecta tu adaptador Bluetooth", "Plug in your Bluetooth adapter", "Conecte seu adaptador Bluetooth") \
    X(S_WIZ_DONGLE,       "Conéctalo a un puerto USB de la consola, sin hubs. Lo probaremos automáticamente.", "Plug it into a USB port on the console, without a hub. We will test it automatically.", "Conecte-o a uma porta USB do console, sem hub. Vamos testá-lo automaticamente.") \
    X(S_WIZ_WAITING,      "Esperando el adaptador", "Waiting for the adapter", "Aguardando o adaptador") \
    X(S_WIZ_NOTHING,      "Aún no detectamos nada. Prueba otro puerto o desconéctalo y vuelve a conectarlo.", "Nothing detected yet. Try another port, or unplug it and plug it back in.", "Nada detectado ainda. Tente outra porta ou desconecte e conecte de novo.") \
    X(S_WIZ_OK_TITLE,     "¡Tu adaptador es compatible!", "Your adapter is compatible!", "Seu adaptador é compatível!") \
    X(S_WIZ_OK_FMT,       "Chip detectado: %s\n\nYa puedes emparejar tus mandos y audífonos desde el menú principal. Si deseas escuchar música, selecciona tu carpeta de MP3 en Música.", "Detected chip: %s\n\nYou can now pair your controllers and headphones from the main menu. To play music, select your MP3 folder in Music.", "Chip detectado: %s\n\nJá pode parear seus controles e fones no menu principal. Para ouvir música, selecione sua pasta de MP3 em Música.") \
    X(S_WIZ_FAIL_TITLE,   "Tu adaptador aún no es compatible", "Your adapter is not supported yet", "Seu adaptador ainda não é compatível") \
    X(S_WIZ_FAIL_REJECT_FMT, "Detectamos un adaptador que Blue360 todavía no reconoce (%04X:%04X).", "We found an adapter Blue360 does not recognize yet (%04X:%04X).", "Detectamos um adaptador que o Blue360 ainda não reconhece (%04X:%04X).") \
    X(S_WIZ_FAIL_START_FMT,  "Blue360 reconoció el adaptador (%04X:%04X), pero no logró ponerlo en marcha.", "Blue360 recognized the adapter (%04X:%04X) but could not start it.", "O Blue360 reconheceu o adaptador (%04X:%04X), mas não conseguiu iniciá-lo.") \
    X(S_WIZ_FAIL_ASK,     "Si nos envías un reporte, intentaremos hacerlo compatible en una próxima versión.", "If you send us a report, we will try to support it in a future version.", "Se você nos enviar um relatório, tentaremos torná-lo compatível numa próxima versão.") \
    X(S_T_LOG_SAVING,     "Guardando registro en USB", "Saving log to USB", "Salvando registro no pendrive") \
    X(S_T_LOG_OK,        "Registro copiado a la memoria USB", "Log copied to the USB drive", "Registro copiado para o pendrive") \
    X(S_UPD_TITLE_FMT,    "Hay una nueva versión: Blue360 v%s", "A new version is available: Blue360 v%s", "Nova versão disponível: Blue360 v%s") \
    X(S_UPD_REPAIR_FMT,   "Tu plugin es viejo: reinstalar v%s", "Your plugin is old: reinstall v%s", "Seu plugin é antigo: reinstalar v%s") \
    X(S_UPD_UPDATE,       "Actualizar", "Update", "Atualizar") \
    X(S_UPD_LATER,        "Ahora no", "Not now", "Agora não") \
    X(S_UPD_DL_FMT,       "Descargando actualización... %d%%", "Downloading update... %d%%", "Baixando atualização... %d%%") \
    X(S_UPD_DL_BODY,      "No apagues la consola.", "Do not turn off the console.", "Não desligue o console.") \
    X(S_UPD_DONE_TITLE,   "Actualización instalada", "Update installed", "Atualização instalada") \
    X(S_UPD_DONE_BODY,    "Reinicia la consola para usar la versión nueva.", "Restart the console to use the new version.", "Reinicie o console para usar a nova versão.") \
    X(S_UPD_FAIL_TITLE,   "No se pudo actualizar", "The update failed", "Não foi possível atualizar") \
    X(S_UPD_FAIL_BODY,    "Revisa la conexión a internet e inténtalo de\nnuevo la próxima vez que abras Blue360.", "Check the internet connection and try again\nthe next time you open Blue360.", "Verifique a conexão com a internet e tente\nnovamente na próxima vez que abrir o Blue360.") \
    X(S_OPT_UPD,          "Buscar actualizaciones", "Check for updates", "Procurar atualizações") \
    X(S_OPT_UPD_DESC,     "Pulsa A para buscar una versión nueva de\nBlue360 en GitHub, descargarla e instalarla.\nLa consola necesita conexión a internet.", "Press A to look for a new Blue360 version\non GitHub, download it and install it.\nThe console needs an internet connection.", "Pressione A para procurar uma nova versão\ndo Blue360 no GitHub, baixar e instalar.\nO console precisa de conexão com a internet.") \
    X(S_UPD_CHECKING,     "Buscando actualizaciones...", "Checking for updates...", "Procurando atualizações...") \
    X(S_UPD_LATEST,       "Ya tienes la última versión.", "You have the latest version.", "Você já tem a versão mais recente.") \
    X(S_UPD_NOCONN,       "No se pudo conectar con GitHub:", "Could not reach GitHub:", "Não foi possível conectar ao GitHub:") \
    X(S_UPD_OK,          "Aceptar", "OK", "OK") \
    X(S_RESTART_NOW,     "Reiniciar ahora", "Restart now", "Reiniciar agora") \
    X(S_INST_TITLE,      "Blue360 todavía no está instalado", "Blue360 is not installed yet", "O Blue360 ainda não está instalado") \
    X(S_INST_BODY,       "Puedo copiar el plugin al disco duro y agregarlo\na launch.ini por ti. Tu launch.ini actual se\nguarda como launch.ini.bak.", "I can copy the plugin to the hard drive and add\nit to launch.ini for you. Your current launch.ini\nis saved as launch.ini.bak.", "Posso copiar o plugin para o disco rígido e\nadicioná-lo ao launch.ini. Seu launch.ini atual\nfica salvo como launch.ini.bak.") \
    X(S_INST_DO,         "Instalar", "Install", "Instalar") \
    X(S_INST_DONE_TITLE, "Plugin instalado", "Plugin installed", "Plugin instalado") \
    X(S_INST_DONE_BODY,  "Reinicia la consola para activar Blue360.", "Restart the console to turn Blue360 on.", "Reinicie o console para ativar o Blue360.") \
    X(S_INST_DISABLED_FMT, "Se desactivaron %d plugins que ya vienen dentro\nde Blue360 (UsbdSecPatch / hiddriver360).", "%d plugins already built into Blue360 were\nturned off (UsbdSecPatch / hiddriver360).", "%d plugins que já vêm no Blue360 foram\ndesativados (UsbdSecPatch / hiddriver360).") \
    X(S_INST_FAIL_TITLE, "No se pudo instalar", "Could not install", "Não foi possível instalar") \
    X(S_INST_NO_DL,      "No encontré launch.ini en el disco duro ni en la USB.\nBlue360 necesita DashLaunch instalado.", "No launch.ini found on the hard drive or USB.\nBlue360 needs DashLaunch installed.", "Nenhum launch.ini no disco rígido nem no USB.\nO Blue360 precisa do DashLaunch instalado.") \
    X(S_INST_NO_SLOT,    "launch.ini no tiene ranuras libres (plugin1-5).\nLibera una y vuelve a abrir Blue360.", "launch.ini has no free plugin slot (plugin1-5).\nFree one and open Blue360 again.", "launch.ini não tem espaço livre (plugin1-5).\nLibere um e abra o Blue360 novamente.") \
    X(S_INST_WRITE,      "No se pudo escribir en el disco duro.\nCopia bt360.xex a mano (ver la guía en GitHub).", "Could not write to the hard drive.\nCopy bt360.xex by hand (see the GitHub guide).", "Não foi possível gravar no disco rígido.\nCopie o bt360.xex manualmente (veja o guia no GitHub).") \
    X(S_T_LOG_FAIL,       "No se encontró una memoria USB", "No USB drive found", "Nenhum pendrive encontrado") \
    X(S_OPT_SFX_DESC,     "Activa o silencia los sonidos clásicos de Xbox 360\nal moverte por este menú.\n\nNo afecta el volumen de tus audífonos.", "Turn the classic Xbox 360 sounds on or off\nwhile you move through this menu.\n\nIt does not change your headset volume.", "Ative ou desative os sons clássicos do Xbox 360\nao navegar por este menu.\n\nNão altera o volume do seu fone.") \
    X(S_OPT_LANG_DESC,    "Elige el idioma de este menú y de los avisos\nde la consola. En Automático se usa el\nidioma configurado en tu Xbox 360.", "Choose the language for this menu and the\nconsole notifications. Automatic uses the\nlanguage set on your Xbox 360.", "Escolha o idioma deste menu e dos avisos\ndo console. No Automático, é usado o\nidioma configurado no seu Xbox 360.") \
    X(S_OPT_SC_INTRO,     "Funcionan dentro de cualquier juego:", "They work inside any game:", "Funcionam em qualquer jogo:") \
    X(S_OPT_SC_BODY,      "• Palanca derecha arriba o abajo:\n  subir o bajar el volumen de los audífonos\n\n• Presionar la palanca derecha:\n  silenciar o reactivar el sonido\n\n• LB + RB + BACK (2 segundos):\n  buscar dispositivos nuevos", "• Right stick up or down:\n  turn the headset volume up or down\n\n• Press the right stick:\n  mute or unmute the sound\n\n• LB + RB + BACK (2 seconds):\n  search for new devices", "• Alavanca direita para cima ou para baixo:\n  aumentar ou diminuir o volume do fone\n\n• Pressionar a alavanca direita:\n  silenciar ou reativar o som\n\n• LB + RB + BACK (2 segundos):\n  procurar novos dispositivos") \
    X(S_ABOUT_LINE,       "Blue360 v3.4.0 para Xbox 360", "Blue360 v3.4.0 for Xbox 360", "Blue360 v3.4.0 para Xbox 360") \
    X(S_OPT_GUIDE_MENU,   "Menú en la Guía Xbox", "Xbox Guide menu", "Menu no Guia Xbox") \
    X(S_OPT_GUIDE_MENU_DESC, "Activa o desactiva Multimedia Blue360 dentro de la Guía Xbox (dashboard 17559).\n\nRequiere reiniciar la consola para aplicar el cambio.", "Enable or disable Multimedia Blue360 inside the Xbox Guide (dashboard 17559).\n\nRequires restarting the console to take effect.", "Ativa ou desativa o Multimedia Blue360 dentro do Guia Xbox (dashboard 17559).\n\nRequer reiniciar o console para aplicar.") \
    X(S_ABOUT_ROLE,       "Creador de Blue360", "Creator of Blue360", "Criador do Blue360") \
    X(S_BYLINE,           "por sebastian09781", "by sebastian09781", "por sebastian09781") \
    X(S_QR_HINT,          "Escanea el código QR para ver\nel proyecto en GitHub.", "Scan the QR code to see the\nproject on GitHub.", "Escaneie o código QR para ver\no projeto no GitHub.") \
    X(S_ABOUT_ADAPTER_FMT,"Adaptador: %s  •  Guardados: %lu", "Adapter: %s  •  Saved: %lu", "Adaptador: %s  •  Salvos: %lu") \
    X(S_NOT_DETECTED,     "No detectado", "Not detected", "Não detectado") \
    X(S_CREDITS_TITLE,    "Créditos y proyectos base:", "Credits and base projects:", "Créditos e projetos base:") \
    X(S_CREDITS_LIST,     "• BT360 de Tupapa2712 (proyecto base)\n• BTstack (BlueKitchen) y BlueRetro\n• Trinculo54/XB360_DASH (menú Configuración)\n• JoaoCarlosPereira/xbox360-bluetooth\n• InvoxiPlayGames (UsbdSecPatch)\n• EinTim23 (hiddriver360)\n• Material Design Icons y Simple Icons\n• Dibujo del control: Grumbel (Open Clip Art, CC0)","• BT360 by Tupapa2712 (base project)\n• BTstack (BlueKitchen) and BlueRetro\n• Trinculo54/XB360_DASH (Settings menu)\n• JoaoCarlosPereira/xbox360-bluetooth\n• InvoxiPlayGames (UsbdSecPatch)\n• EinTim23 (hiddriver360)\n• Material Design Icons and Simple Icons\n• Controller drawing: Grumbel (Open Clip Art, CC0)","• BT360 de Tupapa2712 (projeto base)\n• BTstack (BlueKitchen) e BlueRetro\n• Trinculo54/XB360_DASH (menu Configurações)\n• JoaoCarlosPereira/xbox360-bluetooth\n• InvoxiPlayGames (UsbdSecPatch)\n• EinTim23 (hiddriver360)\n• Material Design Icons e Simple Icons\n• Desenho do controle: Grumbel (Open Clip Art, CC0)")\
    X(S_OPT_QUIT_DESC,    "Cierra Configuración de Bluetooth y regresa\na tu menú principal.", "Closes Bluetooth Settings and returns to\nyour dashboard.", "Fecha as Configurações de Bluetooth e volta\nao seu menu principal.") \
    X(S_T_SFX_ON,         "Sonidos activados", "Sounds on", "Sons ativados") \
    X(S_T_SFX_OFF,        "Sonidos silenciados", "Sounds off", "Sons desativados") \
    X(S_OPT_PREF_AUDIO,   "Audífonos al encender", "Headset at power-on", "Fone ao ligar") \
    X(S_PREF_AUTO,        "Automático (el último usado)", "Automatic (last used)", "Automático (o último usado)") \
    X(S_OPT_PREF_DESC,    "Elige qué audífonos intenta conectar primero\nla consola al encenderse. En Automático se\nusan los últimos que estuvieron conectados.", "Choose which headset the console tries to\nconnect first when it turns on. Automatic\nuses the last one that was connected.", "Escolha qual fone o console tenta conectar\nprimeiro ao ligar. No Automático, é usado\no último que esteve conectado.") \
    X(S_OPT_AUTORC,       "Reconectar audífonos solos", "Auto-reconnect headsets", "Reconectar fones sozinho") \
    X(S_OPT_AUTORC_TITLE, "Reconectar audífonos automáticamente", "Reconnect headsets automatically", "Reconectar fones automaticamente") \
    X(S_OPT_YES,          "Sí", "Yes", "Sim") \
    X(S_OPT_NO,           "No", "No", "Não") \
    X(S_OPT_AUTORC_DESC,  "Con Sí, la consola busca tus audífonos\nguardados cada cierto tiempo hasta encontrarlos.\n\nCon No, solo se conectan cuando los enciendes\no cuando los eliges en Audio. Úsalo si tienes\nvarios audífonos y no quieres que se cambien solos.", "With Yes, the console keeps looking for your\nsaved headsets until it finds one.\n\nWith No, they only connect when you turn\nthem on or pick them in Audio. Use it if you\nhave several headsets and want no surprises.", "Com Sim, o console procura seus fones salvos\nde tempos em tempos até encontrá-los.\n\nCom Não, eles só conectam quando você os liga\nou os escolhe em Áudio. Use se você tem vários\nfones e não quer que troquem sozinhos.")

#define BT360_STR_ENUM(id, es, en, pt) id,
#define BT360_STR_ROW(id, es, en, pt)  { es, en, pt },

typedef enum _BT360_STR_ID {
    BT360_STRINGS(BT360_STR_ENUM)
    S_COUNT
} BT360_STR_ID;

static const char* const g_strTab[S_COUNT][3] = {
    BT360_STRINGS(BT360_STR_ROW)
};

/* Active language column: 0 = Español, 1 = English, 2 = Português (set by lang_apply() in main.c) */
static int g_lang = 0;
#define L(id) (g_strTab[(id)][g_lang])

#endif /* BT360_MANAGER_LANG_H */

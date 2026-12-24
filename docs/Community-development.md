# Informe histórico de desarrollo (anterior a Community Edition RC.1)

Este documento conserva el informe de una compilación parcial anterior y sus limitaciones ya no describen la candidata actual. Usa `Community-rc1.md` para la matriz vigente y `PR5-sardinecat-integration.md` para la integración más reciente.

Base publicada: v1.1.3-pre-release, commit daf83cda070e458b1bbc59a2a01f267da7ab3aec. Rama local: development/v2.0.0-community. Esta compilación es una entrega parcial y permanece pendiente de los criterios de la candidata completa.

## Instalación en un entorno aislado

1. Usa una copia de un runner LARP con ViceHook y una copia de los recursos del juego que coincidan con la revisión admitida por v1.1.3. El instalador parchea las copias de `data.rpf` y `data/ttdb/ui/ttdb_ui.ttpf` tras verificar SHA-256.
2. Cierra el runner. Ejecuta `TheBigRadVIoSetup.exe`, elige idioma, selecciona el runner y la carpeta de recursos y pulsa **Instalar**. Para una instalación gestionada anterior, pulsa **Actualizar**.
3. Para Spotify de escritorio, sigue la prueba de salida que ofrece el instalador. Para música local, con el runner cerrado, abre `mods/TheBigRadVIo.ini` (o `bin/mods/TheBigRadVIo.ini`), elige `[Source] Mode=folder` y pon la ruta absoluta de tu carpeta musical en `Folder`. La música local prescinde de Spotify, Internet y de la salida silenciosa. Reinicia el runner para cambiar de fuente.
4. Con la estación seleccionada y el juego en primer plano, usa Ctrl+Alt+F6/F7/F8 para pausa, siguiente y anterior en modo local. Ctrl+Alt+F9/F10 ajusta la ganancia espacial. Las teclas y los botones XInput se configuran en [Controls]. El mando viene desactivado de fábrica.
5. Cierra el juego y usa **Desinstalar** desde el mismo EXE. Conserva el INI personalizado. El instalador de esta compilación gestiona un runner por carpeta de recursos.

Los binarios sueltos del ZIP sirven para inspección. El EXE gráfico incluye su runtime privado verificado de Node.js. El código fuente correspondiente del mod está en `TheBigRadVIo-source.zip`. Para compilarlo ejecuta `build.cmd` con Visual Studio C++ x64 y Windows SDK. El instalador se recompila con `installer/Build.ps1` y el binario exacto de Node.js indicado en `installer/third-party/Node-runtime.txt`.

## Cambios

- Se conserva el motor de audio espacial de la base. El decodificador local transmite PCM acotado desde un hilo del auxiliar de audio. Usa Media Foundation y el almacén de propiedades de Windows para etiquetas y miniaturas.
- La fuente predeterminada continúa siendo Spotify de escritorio. La detección por nombre original del PE permite reconocer ejecutables LARP renombrados que conservan ese campo.
- Los controles y la ganancia local se limitan al contexto de estación seleccionada. La ganancia usa la transición del procesador espacial y se conserva en el INI.
- Las notificaciones de estación y canción son optativas e independientes. El ajuste legado ShowInGameNotifications sigue siendo el valor de respaldo. Las pausas temporales de audio conservan la secuencia de la última notificación.
- El instalador bilingüe se genera a partir de la rama actual y verifica el runtime privado. El botón de desinstalación conserva el INI modificado.

## Compatibilidad y limitaciones

| Objetivo | Evidencia disponible |
| --- | --- |
| LARP y LARP Pre-release con ViceHook | Compilación x64 y ruta de carga heredada. Detección, estado y actualización probados con fixtures. Juego pendiente. |
| Ejecutable LARP renombrado | Se reconoció la identidad PE en un proceso sintético y se rechazó la instalación mientras se ejecutaba. El descubrimiento depende de las rutas exploradas y del nombre original embebido. |
| VISE | Se revisaron el adaptador del PR y el SDK ABI 1.1. La compilación entregada no incluye adaptador VISE. |
| VODKA v0.5.1 y posteriores | Referencia v0.5.1 identificada en f57e5a411579db2e26a36be780c8c8ae8c1424bc. Compatibilidad pendiente. |
| Dos loaders o recursos compartidos | Garantía de integración pendiente. El instalador existente aplica hashes y rechaza recursos ya modificados. |
| Música local | PCM decodificado en los seis formatos solicitados con fixtures Windows de 44,1 kHz estéreo. Otros parámetros, controladores y Windows N requieren validación. Para Windows N se necesitan los componentes multimedia de Windows. |
| Spotify de escritorio | Captura y controles de pausa heredados. Sesión, audio espacial y cambios de dispositivo por validar en juego. |
| Apple Music, TIDAL, Deezer, YouTube Music, VLC y navegadores | Sin validación de sesión, controles ni captura aislada. No se habilitan en esta compilación. |
| Tarjeta multimedia | Pendiente. La miniatura local se extrae para integración futura. |

## Pruebas y rendimiento

- Compilados desde la etiqueta y desde el árbol de desarrollo los tres componentes x64. El autocontrol del puente de metadatos pasó durante la compilación.
- Instalador gráfico y comprobador de audio compilados. Autocontrol del instalador en instalación sintética con estructura `bin/mods`.
- Actualización aislada con los tres binarios compilados de la etiqueta oficial. Tras actualizar, sus hashes coincidieron con los nuevos binarios y el INI personalizado conservó su SHA-256.
- El instalador rechazó recursos sintéticos ajenos a la revisión conocida sin alterarlos. No se validó instalación ni restauración de los recursos reales, desinstalación completa, interrupciones o propietarios compartidos.
- Decodificación PCM verificada con WAV, MP3, FLAC, M4A, AAC y WMA. El fixture WAV incluyó subcarpetas y un archivo dañado. El MP3 con carátula incluyó título y artista; la lectura del nombre base se vio con el WAV sin etiquetas. Volumen en juego, aleatoriedad, eliminación de archivos durante reproducción y estrés sostenido permanecen pendientes.
- Autocontrol de DSP aprobado para dirección estéreo, atenuación, límite de picos y transición. El volumen actualiza la ganancia del mezclador. La decodificación vive fuera del juego. Aún faltan mediciones comparativas de CPU, RAM, VRAM, tiempos de cuadro y estabilidad contra v1.1.3 en el hardware de referencia.

## Metadatos nativos

El puente marca las escrituras con una secuencia par/impar. El selector existente encola cambios y vuelve a resolver los índices de los widgets en una pasada nativa, evitando conservar punteros a widgets entre pasadas. La secuencia pendiente se limpia antes de comprobar si los textos escritos coinciden y el encolado requiere dos observaciones seguidas del estado activo. Son puntos observables en el código. Falta una traza en juego para atribuir el síntoma a una de esas condiciones, a la caché o a la ausencia de pasadas. Se conservó la lógica nativa de v1.1.3.

## Créditos y procedencia

- Alex Guale Muñoz, proyecto original Spotify Radio y base de la integración.
- Yannam-Builds, autor Git DeccanHYD, PR 3. Se seleccionaron el reproductor local y su puente del commit 2e1b3a3 y se adaptaron a Spotify Radio. La detección y la titularidad de recursos del fork se revisaron. El adaptador VISE se apartó al comprobar que su `nativeExists` devolvía la disponibilidad global de natives en lugar de verificar cada hash y que el cierre no resolvía el ciclo de vida de las fibras. La captura genérica, la marca ViceWave, GameSound, el editor, el registro en Windows y el overlay del fork quedaron fuera del paquete.
- Yuykkk, commit 863adb9404a419c78c5242b40d9d8a31de3ea66a. Se incorporó la activación optativa de avisos, con dos ajustes y conservación de la secuencia en silencios temporales. Se mantuvo la autoría en Git.
- ViceHook y LarpCity aportan el ecosistema de carga. VISE, de letilav0, y VODKA, de skuza-oss, se consultaron como referencia y se distribuyen por separado. El ZIP incluye GPL-3.0 y los avisos del Node.js privado. El código de Node.js 26.14.0 se obtiene de https://nodejs.org/dist/v26.14.0/node-v26.14.0.tar.xz.

## Sesión manual en el juego

Ejecutar esta sesión una vez que se integren y verifiquen los adaptadores y el instalador universal. Reservar una única sesión en una copia del juego.

1. Con los loaders admitidos, abrir el juego y comprobar que aparece una sola estación y arranca un solo conjunto de auxiliares. Repetir con ambos loaders activos.
2. Probar Spotify y música local, cambiar de pista con el selector visible y registrar si título y artista cambian sin salir de la estación. Comprobar tarjeta, avisos y controles con las opciones activadas y desactivadas.
3. Entrar y salir de un vehículo, alejarse, retunar, pausar, cambiar el dispositivo de salida y cerrar Spotify durante la reproducción. Confirmar silencio, direccionalidad, atenuación, reconexión y restauración de la ruta.
4. Repetir una ruta corta con v1.1.3 y la candidata con iguales gráficos, audio y runner. Capturar CPU, memoria, VRAM y tiempos de cuadro. Conservar logs y mediciones.

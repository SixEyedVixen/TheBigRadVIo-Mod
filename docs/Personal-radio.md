# Auriculares, radios portátiles y parlantes

El commit local `667d12e` conserva el estado de volumen que el usuario confirmó en VODKA. La referencia de esta integración es el tag `v1.2.0-alpha.18` de SardineCat, commit `c94d4b6fcbe603bfa12edc2f04ced49cbbb7c095`. Esa versión incluye la lógica portátil que no estaba en el diff del PR #5. El autor documentó pruebas de los controles de la radio portátil en ViceHook, con el juego en inglés y un DualSense Edge. [Código fuente](https://github.com/SardineCat/LARP-SpotifyRadio/tree/c94d4b6fcbe603bfa12edc2f04ced49cbbb7c095/ytmdesktop) · [Notas del fork](https://github.com/SardineCat/LARP-SpotifyRadio/releases/tag/v1.2.0-alpha.18)

| Comportamiento | Adaptación a Community Edition |
| --- | --- |
| Headgear | Usa el mismo nativo `PED::IS_PED_ON_FOOT` y una sintonía nueva y estable en el selector personal. La última estación del coche no activa los auriculares. La salida personal usa estéreo al nivel configurado para cabina. |
| Radio portátil o parlante | Sigue la selección de WKTT del menú cuando el sintonizador del personaje está inactivo. Conserva la espera y la confirmación de una nueva selección. La coordenada se toma del personaje al sintonizar junto al parlante, igual que en el fork. |
| Encendido y volumen | Lee los textos nativos de potencia y volumen, y el estilo de apagado. Los niveles bajo, medio y alto multiplican la ganancia exterior una sola vez por 0,30, 0,60 y 1,00. Un mando compatible puede aportar la pulsación de encendido como respaldo cuando el diálogo portátil es reciente. Se reconocen los textos ingleses del fork y las variantes españolas definidas en el parser. |
| Posición y transición | El portátil usa la misma atenuación y paneo del mezclador espacial, con 35 m por defecto. Auriculares, portátil y coche se turnan en una sola voz. El mezclador aplica su transición existente al cambiar de fuente, incluso al pasar de estéreo directo a exterior posicional. |
| Reproducción | La orden se entrega al auxiliar de la fuente elegida. Local pausa y reanuda su cola. Spotify, YTMDesktop y ytm-rs actúan sobre su sesión multimedia identificada. YTMDesktop y ytm-rs conservan su preferencia de reproducción automática al sintonizar. |

Los dispositivos personales usan el selector del juego. Un parlante sin ese selector no se identifica automáticamente. El punto de sonido portátil queda fijo al sintonizar y no sigue a un objeto que se mueve. Se mantienen los 35 m del coche al bajarse. El comportamiento de alpha.18 que pausa YTMDesktop y silencia el coche al salir queda fuera de esta integración porque cambiaría esa reproducción exterior.

El observador de potencia y volumen comparte los callbacks existentes de interfaz y solo lee sus widgets. El escritor de título y artista sigue en el mismo pase de layout. El audio usa el mismo procesamiento, límites, normalización y configuración de volumen que el commit validado.

## Prueba en VODKA

1. Cierra VODKA y su launcher. En el instalador experimental, elige **Actualizar** para el cargador que estás probando.
2. Selecciona Spotify, YTMDesktop, ytm-rs o música local como antes. Para que YTMDesktop o ytm-rs arranquen una sesión inicialmente pausada al sintonizar, activa su opción de reproducción automática en el instalador.
3. Con el personaje a pie, cambia de una estación de stock a Spotify Radio en **Headgear/Auriculares**. Comprueba estéreo y título/artista mientras cambia la pista. Para el portátil, párate junto a la radio o parlante, selecciona Spotify Radio en ese dispositivo y prueba encendido, apagado, los tres niveles y distancia.
4. Acércate y aléjate del punto de sintonía, luego entra y sal de un vehículo. Comprueba que cada origen toma el relevo sin duplicar la música ni cambiar el volumen maestro. Haz la misma prueba con el otro cargador y guarda, si falla, el log del loader y los dos logs de Spotify Radio.

Como respaldo a pie, **Ctrl+Shift+H** alterna auriculares y **Ctrl+Shift+P** alterna un emisor portátil en el punto actual. Estos atajos requieren que el juego tenga el foco y los controles estén activos. Para desactivar los dispositivos personales, cierra VODKA y usa `Enabled=0` en `[PersonalRadio]` del INI.

`build.cmd --verify-audio` ejecuta las pruebas de detección, encendido, transición, distancia, paridad, metadatos y transporte local con XAudio2 de Windows. Verificar el software y reconocer el nativo en el perfil instalado de VISE no sustituye la prueba real del selector y los dispositivos en el juego.

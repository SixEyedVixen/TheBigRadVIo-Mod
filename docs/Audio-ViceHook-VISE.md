# Audio de ViceHook y VISE

El commit local `ff99d0d` conserva la compilación en la que el usuario confirmó el refresco de metadatos con la rueda abierta. Esta compilación experimental cambia la entrega del estado espacial y la lectura de volumen.

## Qué mostraron los logs de VODKA

En los tramos de reproducción sostenida de la muestra de ViceHook, la edad máxima del estado espacial rondó 94–141 ms. En VISE hubo tramos con cientos de paquetes enviados a XAudio2 y edades de hasta 1.610 ms. En otros tramos VISE llegó a 3.891 ms, incluyendo periodos de silencio. En esas muestras no se registraron pérdidas de cola ni errores de envío a XAudio2. El log del host indica que el tick de VISE espera un contexto de script con un contenedor de recursos válido. La regularidad de ese tick es distinta de la del auxiliar de audio. [Notas de VISE](https://github.com/letilav0/VISE/releases)

Los logs usaron Spotify en ViceHook y YTMDesktop en VISE. No sirven para comparar sonoridad absoluta en dB ni para atribuir cada desnivel al mismo evento. Sí muestran que captar PCM y entregar el estado del vehículo son operaciones con cadencias distintas.

La versión anterior leía la ganancia, la posición dentro o fuera, la atenuación de diálogo y la temporización por separado. Podía usar la ganancia de una publicación con los indicadores de la siguiente. VISE también podía perder la retención de cabina cuando el lector de pausa devolvía temporalmente estado desconocido, aunque el último estado confirmado siguiera siendo juego activo.

## Política compartida

- El auxiliar de Spotify, YTMDesktop, ytm-rs y carpeta aplica la misma lectura coherente y el mismo mezclador de ViceHook. Se mantiene la normalización, la transición de 170 ms por defecto y el límite dinámico de picos. XAudio2 se usa a ganancia unitaria en reproducción normal y su volumen de voz se usa para silenciar ante pausa o receptor apagado.
- Una muestra de cabina ya verificada con Spotify Radio sintonizada puede conservar su ganancia hasta 2,5 s. El receptor apagado y la pausa confirmada cancelan esa retención. La muestra exterior caduca a los 400 ms y el alcance exterior conserva su valor predeterminado de 35 m.
- Spotify y música local leen `[Spatial] RadioVolume` como factor de 0 a 1. YTMDesktop lee `[YTMDesktop] MasterVolume` y ytm-rs lee `[YTMRs] MasterVolume` como porcentajes independientes de 0 a 200. Así, `0.75` y `75` significan el mismo factor de ganancia. El volumen de origen, el dispositivo y la grabación pueden dar salidas distintas. El deslizador guarda el porcentaje en el INI activo y un cambio de casillas conserva el volumen personalizado.
- `SpotifySpatialAudio.log` incluye la configuración efectiva y contadores para retención de cabina, caducidad de una muestra audible y mute. Sirven para separar cortes de estado espacial frente a la cola de PCM.

## Pruebas reproducibles

`build.cmd --verify-audio` compara PCM idéntico y la misma configuración contra el DSP de referencia de ViceHook. La prueba simula entregas de estado frescas y entregas con retrasos de cabina de hasta 1.610 ms. Exige igualdad muestra a muestra, mide diferencias de nivel RMS y comprueba interior, exterior, diálogo, cinemáticas y cambios de nivel. La ruta local también usa Media Foundation, WASAPI por eventos y XAudio2 de Windows con pistas de silencio generadas en carpetas temporales. `node tools/verify-setup.mjs` cubre el comando de configuración que usa el instalador y la persistencia en el INI.

El fallo anterior del verificador XAudio2 se reprodujo con una pista de 100 ms: el test exigía que la posición de reproducción del archivo llegara a 120 ms. El mismo binario aprobó con una pista de seis segundos. La nueva prueba genera la duración adecuada. Un error de salida XAudio2 durante la prueba real puede tener otra causa y se registra aparte.

Para medir la paridad en juego, usa la misma fuente, pista, salida de Windows, INI y vehículo con los dos cargadores. En cada prueba deja sonar la pista en cabina, entra y sal del vehículo, y pausa y reanuda. Guarda el `SpotifySpatialAudio.log` de cada sesión para comparar los estados, los parámetros efectivos y los posibles silencios por caducidad.

# Spotify Radio Setup

Instalador de Spotify Radio v2.0.0 para Windows x64. Abre `SpotifyRadioSetup.exe`, elige el idioma y confirma la ruta del runner. Si no aparece, usa **Examinar**. Elige **Instalar** para una copia limpia o **Actualizar** para conservar la configuración de una instalación gestionada. La carpeta del juego se puede elegir si falta `game-dir.txt`. El panel muestra ViceHook y VISE por separado. **Detección automática** se usa cuando hay un solo cargador apto. Si hay dos, elige uno de forma explícita. Para migrar, selecciona el otro y pulsa **Cambiar cargador**. La transacción reemplaza el adaptador gestionado y conserva el INI y los respaldos. Consulta la [guía bilingüe](../INSTALL.txt) para las cuatro fuentes.

Cierra el runner y reproduce una canción en Spotify de escritorio en **Este equipo**. Pulsa **Configurar audio** para ver la salida principal de Windows, las alternativas y qué salida usa Spotify. En **Abrir mezclador**, asigna solo Spotify a una alternativa físicamente silenciosa y deja el runner en la salida principal. Pulsa **Confirmar y probar**. El instalador comprueba la ruta y reproduce unos tres segundos por la salida principal a volumen bajo. Confirma si la escuchaste antes de abrir el runner. YTMDesktop y ytm-rs requieren su propia ruta alternativa y la música local reproduce directamente desde la carpeta elegida.

**Repetir prueba** comprueba la configuración actual. Puedes volver a **Configurar audio** y confirmar otra salida. Si la prueba previa suena pero el juego queda en silencio, cierra el runner después del intento y usa **Diagnosticar**. El JSON contiene estados, códigos y contadores. Los nombres de canciones, rutas, identificadores y nombres de dispositivos quedan fuera. **Desinstalar** retira Spotify Radio y restaura los recursos respaldados cuando se quita el último runner registrado y se verifican los respaldos.

## Arquitectura

- **Interfaz.** Windows Forms sobre el .NET Framework de Windows. La ventana y el progreso permanecen activos mientras trabajan los procesos auxiliares. La aplicación opera con los permisos del usuario que la abre.
- **Motor.** Se incrustan Node.js x64 y el motor de instalación compilado y empaquetado desde la rama actual. El adaptador de compilación añade consultas de estado, fases de progreso y verificación de audio. Las transacciones, la validación de hashes, la configuración de salida y las restauraciones siguen usando el motor existente.
- **Detección.** Busca instalaciones cerca del ejecutable, en ubicaciones habituales, en el registro de desinstalación y entre procesos LARP activos. Reconoce LARP y VODKA por nombre o metadatos PE y comprueba la estructura del loader. Las rutas no convencionales se pueden elegir manualmente.
- **Audio.** Un auxiliar de configuración incluido únicamente en el EXE reutiliza la inspección Core Audio y la activación WASAPI del código estable. La prueba usa el flujo real de Spotify, limita la reproducción XAudio2 a unos segundos y se detiene si cambia la ruta. La confirmación guarda solo la salida del mod en el INI. El auxiliar del juego se compila desde el mismo árbol de código.
- **Diagnóstico.** El exportador procesa expresiones acotadas sobre los últimos fragmentos de los registros de carga, ViceHook, metadatos y audio. El archivo exportado contiene un esquema fijo de valores técnicos y el resultado de la última prueba de esta ventana.
- **Distribución.** El EXE extrae los nombres permitidos a un directorio temporal aleatorio, ignora opciones externas de Node y lo elimina al salir. Incluye los binarios, el logo, las licencias y el runtime privado verificado de Node.js. Los runners, mod loaders, aplicaciones musicales y recursos originales del juego se obtienen por separado.

## Desarrollo

`Build.ps1` requiere Visual Studio con herramientas C++ x64, Windows SDK, .NET Framework y la copia oficial de Node.js que indica `third-party/Node-runtime.txt`. Verifica el SHA-256 del runtime y compila desde el árbol actual. El usuario final abre únicamente el EXE.

`Build.ps1 -VerifyAudio` añade las pruebas de WASAPI, XAudio2 y reproducción local. `node tools/verify-setup.mjs` desde la raíz del proyecto comprueba los dos cargadores y la recuperación transaccional con recursos simulados.

`Verify.ps1` utiliza copias de los dos recursos necesarios para ensayar instalación, actualización y desinstalación en `mods` y `bin/mods`. La prueba reduce PATH para comprobar que el instalador utiliza su runtime privado. Los originales se leen desde la ruta indicada y las operaciones se limitan a las copias.


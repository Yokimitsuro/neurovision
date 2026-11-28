# NeuroVision

Aplicación de Windows para observar monitores, ventanas, zonas, cámaras y archivos de vídeo, seguir cambios visuales y recordar el texto que aparece brevemente.

## Usar NeuroVision

En una instalación junto a versiones anteriores, abre **NeuroVision Directo.exe** para acceder a las cámaras y al panel de conexiones.

Abre **NeuroVision.exe**, elige un monitor y pulsa **Iniciar observación**. Deja marcada **Leer texto localmente** para que NeuroVision intente reconocer el texto de las zonas que cambian. En **Cronología**, **Solo texto** filtra las lecturas y **Solo marcas** muestra cambios bruscos, intervalos oscuros o casi inmóviles y posibles desplazamientos globales. Selecciona una fila para ver su evidencia y su tiempo.

En el primer inicio, la interfaz usa el idioma de Windows si está disponible en español, inglés o francés. En otros idiomas, muestra la interfaz en inglés. El selector **Idioma** permite elegir una traducción manual o volver a **Idioma del sistema**. La elección manual se guarda en `NeuroVision.ini`, junto al ejecutable cuando la carpeta permite escritura y, si no, en `%LOCALAPPDATA%\NeuroVision`. El idioma de reconocimiento de texto sigue la configuración de Windows.

## Observar solo una ventana o una zona

- **Ventana…** → **Elegir ventana…**. Selecciona una ventana de la lista para iniciar la observación. La captura sigue esa ventana al moverla o redimensionarla, aunque otra quede encima. Si la minimizas, se pausa y se reanuda al restaurarla. En Windows 11, NeuroVision pide capturar sin el borde amarillo; en Windows 10 el borde se mantiene. Una ventana de diálogo independiente puede requerir su propia selección o una zona que la incluya.
- **Zona de pantalla…** → **Marcar zona…**. Arrastra un rectángulo dentro de un monitor y suelta para empezar. **Esc** cancela. La zona queda fija en el monitor y muestra lo que aparezca dentro. Si cambia la disposición de ese monitor, selecciona la zona de nuevo.

Puedes elegir el proveedor en **Avisos IA** y activar **Avisos automáticos** para cualquiera de las fuentes. La lectura local, los detalles visuales y MCP utilizan la imagen de la fuente seleccionada. El recorte de zona se aplica en la GPU antes del análisis. La captura selectiva requiere Windows 10 1903 o posterior y la disponibilidad de Windows Graphics Capture. [Captura de ventanas de Windows](https://learn.microsoft.com/windows/win32/api/windows.graphics.capture.interop/nf-windows-graphics-capture-interop-igraphicscaptureiteminterop-createforwindow)

## Observar una cámara en directo

En **Fuente de vídeo**, elige **Cámara…** y **Elegir cámara…**. Selecciona una cámara integrada, USB o virtual que Windows muestre en la lista. La observación empieza al confirmarla. Puedes usar los mismos avisos automáticos, cronología y lectura local que con otras fuentes. Si la cámara no aparece, comprueba que Windows la detecte y permita el acceso a las aplicaciones de escritorio. [Captura de vídeo con Media Foundation](https://learn.microsoft.com/en-us/windows/win32/medfound/audio-video-capture-in-media-foundation)

## Analizar un vídeo y revisar marcas de cámara

En **Fuente de vídeo**, elige **Archivo de vídeo…** y pulsa **Abrir vídeo…**. NeuroVision decodifica el archivo localmente y analiza los fotogramas siguiendo sus tiempos de presentación. Si la GPU lo admite, la decodificación se hace en ella y el análisis con `--fast` es mucho más rápido; si no, Media Foundation decodifica en la CPU. Prueba primero con un **MP4 con H.264**. Los demás formatos dependen de los códecs de Media Foundation disponibles en Windows. Esta entrada analiza imagen y puede leer texto si activas la opción correspondiente.

También puedes abrir un archivo directamente con `NeuroVision.exe --video "C:\Videos\partida.mp4"`.

En **Cronología**, el filtro **Solo marcas** deja visibles las marcas de cámara y de escena. Un **Posible salto de cámara** indica que varias zonas del encuadre mostraron un desplazamiento brusco coherente tras varios fotogramas estables. **Salto y retorno** indica que la imagen volvió cerca del encuadre anterior en los siguientes 300 ms. El detalle muestra el instante, el desplazamiento aparente en los ejes X e Y y la mejora de coincidencia obtenida al alinear las imágenes. También puedes consultar las marcas en **Memoria** y mediante el conector local.

El mismo detector de escena se usa con la pantalla en directo. Marca cambios bruscos que se mantienen lo suficiente para descartar algunos destellos, imágenes casi oscuras de al menos 0,5 s e imágenes casi inmóviles de al menos 2 s. Las marcas se basan en medidas de la imagen y son independientes del juego o aplicación mostrados. Un menú quieto puede producir una marca de imagen casi inmóvil.

Las marcas se miden desde el primer fotograma de vídeo decodificado. La mejora de coincidencia representa una medida de alineación visual. Los candidatos pueden corresponder a movimientos rápidos intencionados. El detector se centra en desplazamientos globales y puede pasar por alto giros con perspectiva, oclusiones grandes y escenas con poco detalle. Revisa el instante marcado en tu reproductor para confirmar el fallo.

Para producir marcas en NDJSON desde la consola, usa el siguiente comando. Un registro posterior con el mismo `camera_id` añade la hora de retorno a la marca original.

```powershell
E:\neurovision\cli\neurovision.exe --video "C:\Videos\partida.mp4" > camera-events.ndjson
```

Añade `--fast` para procesar el archivo a la velocidad que permita el equipo. Las marcas conservan los tiempos del vídeo y también se emiten como registros `scene_mark`.

[Lectura de vídeo con Media Foundation](https://learn.microsoft.com/en-us/windows/win32/medfound/processing-media-data-with-the-source-reader)

## Consultar la memoria

En **Memoria**, elige un intervalo de 30 segundos, 60 segundos o dos minutos y pulsa **Ver resumen**. Puedes consultarlo mientras la observación continúa o después de detenerla. El resumen muestra los textos en orden de aparición y vincula los avisos de pérdida, reintento y restablecimiento reconocibles en los tres idiomas. El tiempo indicado se mide entre los avisos observados. Si faltan evidencias, el resumen deja constancia de qué avisos se llegaron a ver.

**Detener observación** conserva la cronología para que puedas revisarla. Empezar otra sesión o cerrar la aplicación libera ese historial. La interfaz intenta excluir su propia ventana de la observación. Si Windows no permite hacerlo, puedes moverla a otro monitor.

La lectura usa el idioma compatible de tu perfil de Windows. En el equipo de prueba se verificó español de España. Si el motor OCR no está disponible, la aplicación sigue detectando cambios y te indica el motivo. Los recortes se procesan en memoria. La aplicación no crea archivos de imagen ni necesita conexión para observar o leer texto.

## Conectar un cliente de IA

Abre **Conexiones avanzadas** en NeuroVision. Activa **Compartir eventos por MCP** para que el conector pueda consultar el estado, las regiones de actividad y el texto detectado. Activa **Compartir imagen por MCP** para dar acceso a la imagen de la fuente elegida. Ambas casillas están desactivadas al abrir la aplicación; los avisos automáticos funcionan con ambas desactivadas.

`cli\neurovision_mcp.py` usa el transporte MCP por entrada y salida estándar. Necesita Python 3 y se ejecuta con el mismo usuario y en la misma sesión de Windows que NeuroVision. El intercambio entre ambos procesos se hace en memoria. Si el cliente que configuras utiliza un proveedor en la nube, ese cliente puede incluir el resultado que solicite en el contexto enviado al proveedor.

Puedes registrar el mismo conector en **Codex** (aplicación y CLI) y **Claude Code**. Si ya hay una sesión abierta, vuelve a cargar su configuración MCP o abre una sesión nueva. Ajusta la ruta de Python si tu instalación usa otra ubicación.

```powershell
codex mcp add neurovision -- C:\Python313\python.exe E:\neurovision\cli\neurovision_mcp.py
claude mcp add --transport stdio --scope user neurovision -- C:\Python313\python.exe E:\neurovision\cli\neurovision_mcp.py
```

En **OpenCode v2**, el comando siguiente lo deja disponible en todos tus proyectos. Comprueba el estado con `opencode mcp list` y selecciona un modelo compatible con imágenes en resultados MCP. En OpenCode v1 añade un servidor local en `mcp.neurovision`, con `type` igual a `local` y `command` como una lista de dos rutas, Python y el conector.

```powershell
opencode mcp add neurovision --global -- C:\Python313\python.exe E:\neurovision\cli\neurovision_mcp.py
```

En un cliente que acepte `mcpServers` y servidores locales, como Claude Desktop o Gemini CLI, añade la entrada `neurovision` a su configuración existente.

```json
{
  "mcpServers": {
    "neurovision": {
      "command": "C:\\Python313\\python.exe",
      "args": ["E:\\neurovision\\cli\\neurovision_mcp.py"]
    }
  }
}
```

El cliente puede pedir `neurovision_status` o `neurovision_recent` con un intervalo de 1 a 120 segundos y un límite de resultados. Puedes pedirle «Consulta NeuroVision y dime en qué instantes del vídeo hubo un salto con retorno». Las marcas aparecen en `camera_marks`, con `time_ms`, `return_time_ms`, `x_per_mille`, `y_per_mille` y `match_improvement_percent`. Los chats web necesitan un conector que pueda acceder al proceso local. Una integración propia puede leer la misma salida JSON y ofrecerla como herramienta al modelo que utilice.

```powershell
python E:\neurovision\cli\neurovision_mcp.py --json
```

La salida `--json` indica `available: false` cuando la conexión local está apagada. Con conexión activa, `schema_version` vale `1`, las marcas `*_ms` corresponden a la sesión y `truncated` indica si la instantánea llegó al límite de eventos o lecturas. El conector presenta lo observado como evidencia. La captura se inicia y detiene desde NeuroVision.

[MCP en Codex](https://learn.chatgpt.com/docs/extend/mcp) · [MCP en Claude Code](https://code.claude.com/docs/en/mcp) · [MCP en OpenCode](https://opencode.ai/docs/mcp-servers/) · [Configuración local en Claude Desktop](https://modelcontextprotocol.io/docs/develop/connect-local-servers) · [MCP en Gemini CLI](https://github.com/google-gemini/gemini-cli/blob/main/docs/tools/mcp-server.md)

## Dar acceso a la imagen en directo

Marca **Compartir imagen por MCP** en **Conexiones avanzadas** y empieza a observar la fuente elegida. En el cliente puedes pedir «Usa NeuroVision para ver qué acaba de cambiar en mi pantalla». La app reduce la textura en la GPU y mantiene en memoria hasta doce fotogramas consecutivos, con una resolución máxima de 384 × 216 y una cadencia de hasta unos 15 fotogramas por segundo. La memoria se comparte solo en la sesión y con el mismo usuario de Windows.

Un cliente MCP que acepte imágenes puede llamar a `neurovision_look` con `frames` entre 1 y 6. Recibe las imágenes en orden, junto con sus tiempos, su secuencia y el indicador `live` para distinguir una captura activa de sus últimos fotogramas. Un consumidor que necesite suscribirse continuamente puede usar los comandos siguientes. El flujo NDJSON conserva las marcas de tiempo y el flujo PPM puede alimentarse a un lector de vídeo local sin guardar archivos.

```powershell
python E:\neurovision\cli\neurovision_mcp.py --stream
python E:\neurovision\cli\neurovision_mcp.py --video-pipe
```

Para una captura sin interfaz, inicia `E:\neurovision\cli\neurovision.exe --monitor 0 --share-visual`. En esa modalidad el flujo se cierra al detener el proceso. En la interfaz, al detener la observación quedan disponibles los últimos fotogramas de la sesión hasta que desconectes la opción de imagen o empieces otra sesión. Al desconectarla se elimina su búfer local.

El conector MCP suministra evidencia visual cuando el cliente llama a una herramienta. Para recibir avisos sin abrir un chat, activa el observador descrito en la sección siguiente. La descripción de objetos y escenas depende del modelo visual que conectes. El flujo lleva la imagen de la fuente que elegiste. Windows puede omitir el puntero de hardware y el vídeo protegido.

## Recibir avisos automáticos con la IA que elijas

1. Selecciona la fuente que quieres observar y abre **Avisos IA**.
2. Elige un **Proveedor** y el modo **Narración de cambios** o **Cambios relevantes**.
3. Marca **Activar avisos automáticos** y pulsa **Iniciar observación**. Si ya estás observando una fuente, el motor de avisos arranca al marcar la casilla.

El observador necesita Python 3. NeuroVision lo busca en su propia carpeta y en las carpetas del `PATH`, nunca en la carpeta desde la que se abrió, y avisa si no lo encuentra.

Puedes pulsar **Probar conexión** antes de activar los avisos. NeuroVision envía una imagen de color generada en memoria al proveedor elegido y comprueba que el modelo reconozca el color. La prueba funciona con la observación detenida y solo usa esa imagen. Si eliges un proveedor externo, la consulta puede consumir cuota.

**Narración de cambios** describe la escena inicial y los cambios visibles que identifica, como navegación o cambios de actividad. **Cambios relevantes** se centra en avisos, transiciones y resultados evidentes. Ambos modos presentan las observaciones en la pestaña y como notificaciones de Windows, sujetas a las preferencias del sistema.

| Proveedor | Cómo conectar |
| --- | --- |
| Local · Qwen | Usa el motor instalado en `vision-engine`. Incluye OCR reciente si la lectura local está activada. |
| Codex · OpenAI | Usa Codex CLI o el motor de la app Codex instalado en Windows con tu sesión iniciada. Ejecuta un análisis efímero y usa el modelo configurado en Codex. |
| Claude · Anthropic API | Introduce una clave de la API de Anthropic y un identificador de modelo visual. También puedes usar `ANTHROPIC_API_KEY` si está disponible en el entorno de NeuroVision. |
| Otra IA · API compatible | Introduce la URL completa de Chat Completions, un modelo visual y la clave que requiera ese proveedor. Para OpenAI, por ejemplo, usa `https://api.openai.com/v1/chat/completions`. También admite servicios locales compatibles mediante HTTP en el propio equipo. |

Para usar Gemini, selecciona **Otra IA**, indica `https://generativelanguage.googleapis.com/v1beta/openai/chat/completions` y elige un modelo visual habilitado en tu cuenta. Si usas OpenCode puedes indicar la API y el modelo visual que tengas configurados allí, siempre que su API admita Chat Completions con imágenes. [Compatibilidad de Gemini](https://ai.google.dev/gemini-api/docs/openai)

La pantalla sigue observándose en el equipo mientras el modelo razona sobre secuencias de fotogramas del búfer en memoria. El programa no guarda archivos de captura. En los proveedores externos, activar los avisos envía fotogramas al servicio seleccionado y puede consumir cuota o generar cargos. Las claves introducidas en el formulario se conservan en memoria durante el uso de la aplicación. Las dos casillas de MCP son independientes del observador automático.

Cuando detecta un cambio aislado y pequeño, el observador puede enviar el contexto general y un par de vistas de la misma zona a resolución original, antes y después. Si se sustituye pronto, conserva la última vista disponible antes de que desaparezca. Esto ayuda a leer indicadores, etiquetas y avisos pequeños en pantallas de alta resolución. La detección depende de que el cambio aparezca en los fotogramas del búfer y tenga suficiente evidencia visual.

El observador conserva los cambios pendientes en orden. Agrupa hasta tres escenas en una consulta con proveedores externos compatibles. Cada escena recibe su propia decisión. En las consultas agrupadas envía las vistas de antes y después y puede reutilizar imágenes idénticas. Si la respuesta omite alguna escena, la revisa por separado. También verifica de forma individual las escenas breves y los detalles que el modelo descartó en grupo. Qwen local compara una escena por consulta y reduce las imágenes intermedias idénticas.

La cola admite hasta 12 escenas pendientes y da preferencia a las breves y a los detalles si se llena. El observador deja al menos dos segundos entre el inicio de las consultas externas y espera algo más si el proveedor está saturado. Los avisos conservan entradas individuales en **Avisos IA** y pueden llegar juntos en una notificación de Windows. Las notificaciones son silenciosas, se agrupan con al menos 15 segundos entre una y otra y se omiten mientras **Avisos IA** está a la vista. Desmarca la casilla o pulsa **Detener observación** para parar el envío y las notificaciones.

El observador recuerda avisos recientes e incidencias como errores y desconexiones durante un máximo de 30 minutos. Puede usar ese contexto para relacionar una recuperación visible con un fallo anterior. El contexto se mantiene en memoria durante la sesión, incluso si pausas los avisos o minimizas la ventana que observas. Se reinicia al empezar una observación o cambiar la conexión con la IA.

[Codex App Server](https://learn.chatgpt.com/docs/app-server) · [Visión con Claude](https://platform.claude.com/docs/en/build-with-claude/vision) · [Imágenes en Chat Completions](https://developers.openai.com/api/docs/guides/images-vision?api-mode=chat)

El observador local usa los pesos Qwen3‑VL 2B Instruct GGUF y llama.cpp para Vulkan. Puedes iniciarlo directamente en un monitor por su índice, empezando por cero.

```powershell
& 'E:\neurovision\NeuroVision Directo.exe' --watch-ai 0
```

[Pesos oficiales de Qwen3‑VL](https://huggingface.co/Qwen/Qwen3-VL-2B-Instruct-GGUF) · [Procesamiento multimodal local con llama.cpp](https://github.com/ggml-org/llama.cpp/blob/master/docs/multimodal.md)

## Compilar y probar

| Carpeta | Responsabilidad |
| --- | --- |
| `src/desktop/app/` | Ventana principal: recibe los mensajes de Windows y coordina vistas y servicios. |
| `src/desktop/views/` | Una clase por parte de la ventana: cabecera, barra lateral, pestañas, cronología, memoria, avisos IA y conexiones. |
| `src/desktop/services/` | Sesión de captura, observador de IA, compartición MCP, notificaciones y cola de mensajes entre hilos. |
| `src/desktop/model/` | Datos de la sesión (filas de la cronología y memoria de texto), probados sin ventana. |
| `src/desktop/ui/` | Piezas Win32 comunes: estilo, escala DPI, fuentes, creación y dibujo de controles. |
| `src/desktop/text/`, `dialogs/`, `resources/` | Traducciones y preferencias, selectores de fuente e icono. |
| `src/capture/` | Captura de pantalla, ventanas, vídeo y cámaras. |
| `src/session/` | Coordina la captura, el análisis y la publicación de cada observación. |
| `src/vision/` | Detección de cambios y movimiento, OCR y memoria local. |
| `src/integrations/` | Observador de IA, proveedores, MCP y comunicación local. |
| `src/cli/` | Entrada del ejecutable de consola. |
| `tests/` | Pruebas de idioma, avisos, cronología, teclado, lectura y comunicación MCP. |
| `assets/` | Logotipo original en PNG transparente e icono de Windows en varios tamaños. |
| `samples/` | Vídeo de prueba y un análisis de ejemplo; el vídeo no se guarda en git. |

El logotipo se creó con el generador de imágenes integrado. El archivo ICO usa la misma imagen ajustada a los tamaños de Windows.

<details>
<summary>Prompt del logotipo</summary>

```text
Use case: logo-brand.
Asset type: one finished square logomark for NeuroVision, a native Windows app for live visual perception. It will be used at 16–48 px, including as the Windows app icon and inside a dark navy desktop header.
Subject: a single stylized eye with a clear central lens, drawn with chunky precise mint lines inside a deep teal rounded square. Give the eye an original, restrained optical detail, such as a single offset open ring around its pupil. Keep the silhouette unmistakable at 16 pixels.
Style: flat geometric product identity. Clean solid fills, uniform contours and deliberate negative space. Dark teal tile (#124A43), mint eye (#7DE7CC) and a small bright mint center. The outer canvas beyond the rounded tile must be real transparent alpha. 
Composition: centered, straight on, square, tile fills roughly 92% of the frame with consistent padding. Keep the eye inset noticeably from the edges of the tile. 
No text, initials, border outside the tile, floating parts, additional marks, shadows, gradients, bevels, texture, glossy effects, mockups or watermarks. Output precisely one icon.
```

</details>

Necesitas Windows 10 (1703 o posterior) o Windows 11, CMake 3.21 o posterior, las herramientas C++ de Visual Studio, el SDK de Windows y una GPU compatible con Direct3D 11. Ejecuta en PowerShell desde el directorio del proyecto.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix .
.\NeuroVision.exe
```

La interfaz también se puede abrir desde `build\Release\NeuroVisionApp.exe`. Para registrar eventos o consumirlos desde otro proceso, usa el ejecutable de consola. Los índices de consola empiezan en cero.

```powershell
.\build\Release\neurovision.exe --list
.\build\Release\neurovision.exe --monitor 0 --seconds 15 --ocr > events.ndjson
```

También puedes observar una ventana por parte de su título o una cámara por su índice. `--list-windows` y `--list-cameras` muestran las disponibles.

```powershell
.\build\Release\neurovision.exe --window "Bloc de notas" --seconds 30 --ocr > window.ndjson
.\build\Release\neurovision.exe --camera 0 --seconds 30 > camera.ndjson
```

`--list` enumera los monitores de la sesión. Tras escoger el índice, puedes omitir `--seconds` para observar hasta pulsar `Ctrl+C`. Redirige la salida a un archivo o a un consumidor. Si muestras los eventos en el mismo monitor observado, el texto de la consola genera actividad visual por sí mismo.

Las autopruebas están en un ejecutable aparte, `build\Release\neurovision_selftest.exe`, que no se instala. `ctest` las ejecuta todas; por ejemplo, `--gpu` dibuja texturas en la GPU y comprueba un destello de un fotograma, una región móvil, una escena estática y la conservación de los dos eventos sin observar el escritorio.

## Qué produce el motor

DXGI entrega las actualizaciones del monitor como texturas. Direct3D 11 conserva dos texturas en VRAM y un shader HLSL cuenta los píxeles que cambian por bloque de 32 × 32, usando los tres canales de color. La CPU lee ese recuento compacto, agrupa los bloques con actividad y asocia regiones cercanas entre observaciones. La agrupación admite un bloque sin actividad entre bordes horizontales o verticales.

Con la lectura activada, el motor hace una copia de las regiones seleccionadas antes de que llegue el siguiente fotograma. Una cola acotada conserva esos recortes y un hilo independiente los pasa al OCR de Windows. El resultado conserva el identificador y la hora del fotograma en que se vio el texto. Las etiquetas **Aviso** y **Posible error** se asignan por palabras como «advertencia», «warning», «error» o «fallo».

La salida es NDJSON, con un objeto JSON por línea. `source` indica la geometría al iniciar o reanudar el flujo. Los campos `first_region` y `latest_region` son rectángulos `[izquierda, arriba, derecha, abajo]` en píxeles de la textura, con origen arriba a la izquierda y borde inferior y derecho exclusivos. `dxgi_rotation` es el valor de `DXGI_MODE_ROTATION` para convertir esas coordenadas a la orientación del monitor.

Un evento `visual_activity` conserva su `id` durante su ciclo de vida. `started` indica actividad nueva, `updated` actualiza su posición como máximo cada 100 ms, `ended` indica que han pasado al menos 250 ms sin cambios asociados e `interrupted` indica que se interrumpió la observación. `first_seen_ms`, `last_seen_ms` y `time_ms` usan milisegundos desde el inicio de la sesión. El proceso retiene hasta 128 eventos cerrados en memoria. Si rediriges la salida, el historial de esa sesión queda disponible en el archivo generado.

Con `--ocr`, `reader_status` indica si la lectura está disponible. Cada `reading` incluye el `id` del evento de origen, `time_ms` del recorte, su `region`, el texto y una categoría `text`, `notice` o `possible_error`. El resultado puede llegar después de que se haya cerrado el evento visual.

En `session_end`, `frames_processed` incluye el fotograma inicial de referencia. `frames_coalesced` cuenta las actualizaciones intermedias que DXGI notificó como acumuladas. Durante un juego o vídeo, un cambio puede pasar desapercibido si ocurre enteramente entre las actualizaciones disponibles.

## Alcance de esta etapa

El seguimiento describe regiones de **cambio visual**. Dos regiones cercanas pueden fusionarse y una región deja de generar actividad si permanece estática. Un destello que cae por debajo del umbral de su bloque puede pasar desapercibido. La tasa de procesamiento depende de la GPU, de la lectura síncrona del recuento y de que el consumidor lea la salida. Un cambio de modo invalida la sesión de DXGI y el motor intenta reabrir el mismo monitor. Si Windows deja de dar acceso al escritorio durante la observación, por ejemplo con la pantalla de bloqueo o un aviso de UAC, la observación se pausa con un único `source_disconnected` y se reanuda cuando vuelve el acceso. Con la salida redirigida a otro proceso, la consola se detiene cuando ese proceso deja de leer.

La lectura analiza regiones de hasta 896 × 448 píxeles con un límite de ocho recortes por segundo. El texto muy pequeño, las zonas que cambian demasiado y los avisos sin texto pueden pasar desapercibidos. La categoría «Posible error» sirve como pista para revisar el texto detectado. La memoria identifica secuencias de conexión por frases reconocidas y muestra el texto como evidencia. Su resumen se limita al intervalo seleccionado y se actualiza con cada consulta.

Documentación de Windows. [Duplicación de escritorio](https://learn.microsoft.com/es-es/windows/win32/direct3ddxgi/desktop-dup-api) · [Motor OCR](https://learn.microsoft.com/en-us/uwp/api/windows.media.ocr.ocrengine)

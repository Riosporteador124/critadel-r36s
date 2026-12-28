<h1 align="center">Critadel</h1>
<p align="center"><strong>Port por Dani · R36S</strong><br>PC · FPS pendientes</p>
<p align="center">
  <a href="https://github.com/Riosporteador124/critadel-r36s/releases/tag/r36s-2026-12-23"><img src="critadel.webp" width="760" alt="Critadel · Dani"></a>
</p>
<p align="center">
  <a href="https://github.com/Riosporteador124/critadel-r36s/releases/download/r36s-2026-12-23/critadel-r36s.zip"><img src="https://img.shields.io/badge/Descargar_port-ZIP-c81f35?style=for-the-badge" alt="Descargar port en ZIP"></a>
  <a href="https://riosporteador124.github.io/ports-by-dani/#ports"><img src="https://img.shields.io/badge/Ports_by_Dani-Catálogo-24292f?style=for-the-badge" alt="Catálogo de Ports by Dani"></a>
</p>
<p align="center"><a href="#instalación">Instalación</a> · <a href="#controles">Controles</a> · <a href="#ayuda">Ayuda</a> · <a href="https://github.com/Riosporteador124/critadel-r36s/releases/tag/r36s-2026-12-23">Ver release</a></p>

**Sistemas compatibles según Dani** · dArkOSClone · ArkOSClone · dArkOSRE · dArkOSEN · DavOS

[SHA-256](SHA256SUMS.txt)

[Rendimiento](#rendimiento) · [Licencia MIT](LICENSE)

**Probado por Dani en dArkOSRE, dArkOSClone, dArkOSEN y ArkOSClone.**

Adquiere [Critadel en Steam](https://store.steampowered.com/app/808010/Critadel/). Necesitas tu propia copia original. El ZIP del port no incluye el juego.

**Versión requerida** · Windows v1.1.007b · GameMaker Studio 2.3.7 VM

> **Antes de empezar** · Guarda los originales en tu PC. Tras verificar la instalación, la consola elimina los archivos usados de gamedata. Conserva critadel-pc/userdata/ para proteger tus partidas.

## Código del port

[Explorar el código en GitHub](src/) · [Critadel PC.sh](src/Critadel%20PC.sh)

El preparador en Python organiza la instalación. Los módulos en C gestionan la pantalla, el contador de FPS y la caché de shaders.

- [native-graphics.sh](src/critadel-pc/compat/native-graphics.sh)
- [portcompat.sh](src/critadel-pc/compat/portcompat.sh)
- [port_clocks.py](src/critadel-pc/port_clocks.py)
- [preparar.py](src/critadel-pc/preparar.py)
- [critadel_display.c](src/critadel-pc/source/critadel_display.c)
- [critadel_fps.c](src/critadel-pc/source/critadel_fps.c)
- [portlibs.sh](src/critadel-pc/compat/portlibs.sh)

La carpeta `src/` reúne los archivos de código disponibles en el paquete de distribución. Es una publicación parcial. Faltan componentes para recompilar el port completo desde cero. Para jugar, descarga el ZIP de [Releases](https://github.com/Riosporteador124/critadel-r36s/releases/latest) y usa tu propia copia del juego.

## Instalación

1. Extrae critadel-r36s.zip en ports/ de la microSD. Deja Critadel PC.sh junto a critadel-pc/.
2. En ports/critadel-pc/gamedata/ coloca los datos de tu copia original. Copia juntos data.win, options.ini, text_test_0.txt y los 47 archivos audiogroup*.dat. La lista exacta está en tools/inputs.json.
3. Reserva 500 MiB adicionales. La preparación se realiza sin Internet.
4. Abre Ports → Critadel PC y espera a que termine la preparación. Si la cancelas, abre el port de nuevo para reintentar.

### Comprobación de archivos

Coloca estos tres archivos junto a los 47 archivos de audio directamente en gamedata.

- `ports/critadel-pc/gamedata/data.win`
- `ports/critadel-pc/gamedata/options.ini`
- `ports/critadel-pc/gamedata/text_test_0.txt`

## Controles

Esquema predeterminado del port. Puedes reasignar los botones en Opciones → Controles. L3 y R3 se pulsan presionando el stick correspondiente hacia dentro.

| Control | Acción |
| --- | --- |
| Cruceta o stick izquierdo | Moverte y apuntar en ocho direcciones. |
| Stick derecho | Apuntar en 360°. Tiene prioridad sobre la cruceta y el stick izquierdo. |
| A / Abajo + A | Saltar o confirmar en menús. Abajo + A permite bajar de una plataforma. |
| B | Esquivar o volver atrás en los menús. |
| X o R1 | Disparar. Mantén para ráfagas o armas de carga. |
| Y | Interactuar con cofres, puertas, personajes, tiendas y armas. Si no hay interacción cerca y falta munición en el cargador, recarga. |
| L3 | Recargar manualmente incluso junto a objetos interactivos. |
| L1 | Lanzar una granada o usar el objeto especial. |
| L2 | Pulsa para el arma anterior o mantén para abrir la rueda de armas. |
| R2 | Pulsa para el arma siguiente o mantén para cambiar al arma rápida. |
| R3 | Fijar el objetivo. |
| Select · toque corto | Abrir el mapa de la Torre. |
| Start | Pausar y abrir la PDA. |
| Select + R3 | Mostrar u ocultar los FPS. El contador empieza oculto. |
| Select + Start | Cancelar la preparación o salir del juego. |

### Cómo moverte y disparar a la vez

1. Muévete con el stick izquierdo, apunta con el derecho y dispara con R1. Así puedes mantener ambos pulgares en los sticks.
2. Si estás junto a un cofre y quieres recargar sin abrirlo, pulsa L3 en lugar de Y.
3. Para ver los FPS sin fijar un objetivo, mantén Select antes de pulsar R3.

## Rendimiento

El indicador FPS XX.X/60 muestra los cuadros por segundo frente al límite de 60. Se inicia oculto en cada sesión. No hay un promedio de combate registrado.

## Cómo se adaptó

El preparador verifica los datos de GameMaker con bytecode 17 y aplica la receta v5 sin conexión en Linux ARM64. El mando se detecta al iniciar y los botones se pueden reasignar en Opciones → Controles.

El port ajusta el encuadre a la pantalla y conserva las proporciones de la interfaz. Al importar una partida con los controles predeterminados de PC, adapta el esquema y conserva las asignaciones personalizadas.

## Ayuda

### ¿Cómo conservo mis partidas?

Antes de actualizar, copia ports/critadel-pc/userdata/ al PC. Conserva esa carpeta al instalar una versión nueva.

### ¿Por qué desaparecieron los originales?

Si gamedata queda vacía después de una preparación correcta, abre el juego desde Ports. Solo necesitas volver a copiar los originales para reinstalar.

### ¿Qué reviso si falla la preparación?

Si falla la validación, cuenta los 50 archivos. Compara los nombres de los 47 audiogroup*.dat con tools/inputs.json y comprueba que data.win pertenece a la versión 1.1.007b.

### ¿Dónde encuentro el registro?

Si regresa al menú, revisa ports/critadel-pc/log.txt antes de volver a abrirlo. Compara la versión con critadel-pc/VERSION REQUERIDA.txt. Al informar de un error, indica tu sistema, en qué paso ocurrió y el último mensaje del registro.

## Licencia

La [licencia MIT](LICENSE) cubre el código original y la documentación de Dani. El juego, sus recursos, las marcas y los componentes de terceros conservan sus propias condiciones.

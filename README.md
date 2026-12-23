# Critadel · R36S

![Critadel · Dani](critadel.webp)

**[Descargar critadel-r36s.zip](https://github.com/Riosporteador124/critadel-r36s/releases/download/r36s-2026-12-23/critadel-r36s.zip)** · [Releases](https://github.com/Riosporteador124/critadel-r36s/releases) · [SHA-256](SHA256SUMS.txt)

**Probado por Dani en dArkOSRE, dArkOSClone, dArkOSEN y ArkOSClone.**

Adquiere [Critadel en Steam](https://store.steampowered.com/app/808010/Critadel/). Necesitas tu propia copia original. El ZIP del adaptador no incluye el juego.

**Versión requerida** · Windows v1.1.007b · GameMaker Studio 2.3.7 VM

> **Antes de empezar** · Guarda los originales en tu PC. Tras verificar la instalación, la consola elimina los archivos usados de gamedata. Conserva critadel-pc/userdata/ para proteger tus partidas.

## Instalación

1. Extrae critadel-r36s.zip en ports/ de la microSD. Deja Critadel PC.sh junto a critadel-pc/.
2. En ports/critadel-pc/gamedata/ coloca los datos de tu copia original. Copia juntos data.win, options.ini, text_test_0.txt y los 47 archivos audiogroup*.dat. La lista exacta está en tools/inputs.json.
3. Reserva 500 MiB adicionales. La preparación se realiza sin Internet.
4. Abre Ports → Critadel PC y espera a que termine la preparación. Si la cancelas, abre el port de nuevo para reintentar.

## Controles

- Cruceta o stick izquierdo para moverte y stick derecho para apuntar.
- X o R1 para disparar, A para saltar, B para esquivar e Y para interactuar.
- L3 recarga, L1 usa el objeto especial y L2/R2 cambian de arma.
- R3 fija el objetivo. Select + R3 muestra los FPS. Select abre el mapa y Start pausa.
- Select + Start cancela la preparación o sale del juego.

## Cómo se adaptó

El preparador verifica los datos de GameMaker con bytecode 17 y aplica la receta v5 sin conexión en Linux ARM64. El mando se detecta al iniciar y los botones se pueden reasignar en Opciones → Controles.

## Rendimiento

El contador muestra los cuadros reales frente al límite de 60 FPS. No se ha publicado un promedio de partida.

## Si no arranca

Revisa la versión de PC, el espacio disponible y los nombres de archivo en `critadel-pc/VERSION REQUERIDA.txt`. Para reinstalar, vuelve a copiar los originales desde el PC.

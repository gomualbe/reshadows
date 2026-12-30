# ReShadows: Tenchu, Shadow Assassins en tu PC

[English](README.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · **Español** · [Italiano](README.it.md)

[![Apóyame en Ko-fi](https://img.shields.io/badge/Ko--fi-apoyar%20el%20proyecto-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/gomualbe)
[![Última versión](https://img.shields.io/github/v/release/gomualbe/reshadows?include_prereleases&label=descargar)](https://github.com/gomualbe/reshadows/releases)

**ReShadows** ejecuta **Tenchu: Shadow Assassins** (PSP, Europa) de forma nativa en Steam Deck, Linux, Windows y Mac. Es
una recompilación estática: el código del juego se traduce a C y se compila en tu ordenador, no se emula.
Usa tu propia copia del juego, abre el launcher y juega.

> **¿Te gusta el proyecto?** Es gratuito y lo hago en mi tiempo libre. Un café en
> [Ko-fi](https://ko-fi.com/gomualbe) ayuda a mantenerlo. ¡Gracias a [quienes nos apoyan](SUPPORTERS.md)!

> **Estado: en desarrollo.** La primera misión se ha jugado de principio a fin en Steam Deck y
> Windows, y los guardados funcionan. Las demás misiones aún no se han comprobado, así que puede haber errores.

## Lo que obtienes

- **Una sola ventana**: un launcher a pantalla completa que arranca el juego en la misma ventana.
- **Cualquier mando**, con todos los botones reasignables, incluidos los botones traseros del Steam Deck (L4, L5, R4, R5).
- **Indicaciones de botones que se adaptan a tu mando**: Xbox, PlayStation, Nintendo, Steam Deck o teclado.
- **Gráficos 3D más nítidos**: mayor resolución interna y panorámico (16:9, 21:9) con el renderizado por GPU.
- **El launcher funciona con todo**: mando, teclado, ratón, trackpad y pantalla táctil.
- **Cinco idiomas**, tanto para el launcher como para el juego: inglés, francés, alemán, español e italiano.

Necesitas tu propio dump de la UMD **europea** (**ULES01237**) en formato `.iso`, `.cso`, `.zso` o `.chd`. Ninguna otra
región funciona. Los paquetes no contienen datos del juego ni código del juego: el launcher lo genera a partir de tu copia, una sola vez. Eso
tarda menos de un minuto en un PC rápido y más en un Steam Deck, y vuelve a hacerse tras algunas actualizaciones.

## Jugadores

### Steam Deck y Linux

1. Descarga `ReShadows-v<version>-Linux-x64.AppImage` y dale permisos de ejecución (Propiedades > Permisos).
2. Ábrelo. En el Steam Deck puedes añadirlo a Steam como juego que no es de Steam.
3. Pulsa **Jugar** y elige tu copia. La primera vez, los archivos del juego se copian de ella.

El AppImage necesita glibc 2.38 o posterior (SteamOS 3.7, Ubuntu 24.04 o más reciente).

### Windows

1. Descarga `ReShadows-v<version>-Windows-x64.zip` y descomprímelo en cualquier carpeta donde puedas escribir.
2. Abre `reshadows.exe`.
3. Pulsa **Jugar** y elige tu copia.

### macOS

Para Macs con Apple silicon (M1 o posterior), macOS 11 o posterior.

1. Descarga `ReShadows-v<version>-macOS-arm64.zip`, descomprímelo y mueve **ReShadows** a Aplicaciones.
2. Ábrelo. La app no está notarizada por Apple, así que macOS la bloquea la primera vez: abre Ajustes del Sistema > Privacidad y
   Seguridad, pulsa **Abrir de todas formas** junto a ReShadows y confirma.
3. Pulsa **Jugar** y elige tu copia.

En un Mac solo se ha probado el inicio de la misión 1 hasta ahora.

### RecompLauncher

ReShadows también se puede instalar desde [RecompLauncher](https://recomplauncher.com): cada paquete incluye
`recomplauncher.json`. RecompLauncher comprueba tu copia, configura el juego y hace una copia de seguridad de tus partidas guardadas. «Jugar» abre el juego directamente, y los ajustes están en la página del juego. Después de una actualización, la configuración ya no necesita tu copia.

### Ayuda

Los controles, las carpetas de datos y la solución de problemas están en [packaging/README.txt](packaging/README.txt), también dentro de cada paquete.

## Versiones

| Versión | Novedades |
|---------|------------|
| **v0.1.3** | También funcionan las copias comprimidas: `.chd`, `.cso` y `.zso`, además de `.iso`. |
| v0.1.2 | Desde el launcher se puede apoyar el proyecto: un recuadro de Ko-fi con código QR. README en cinco idiomas. |
| v0.1.1 | RecompLauncher: «Jugar» abre el juego directamente, los ajustes están en la página del juego, actualizaciones sin el `.iso`. |
| v0.1.0 | Primera versión pública: misión 1 jugable de principio a fin. |

Todas las descargas: https://github.com/gomualbe/reshadows/releases

## Créditos

- [psprecomp](https://github.com/sp00nznet/psprecomp) (MIT), de sp00nznet y sus
  [colaboradores](third_party/psprecomp/CONTRIBUTORS.md): el recompilador estático y el runtime de PSP.
- [SDL](https://libsdl.org), [stb_truetype](https://github.com/nothings/stb), [Inter](https://rsms.me/inter/) y
  [FFmpeg](https://ffmpeg.org).

Licencia: [MIT](LICENSE). Licencias de terceros: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Tenchu es una
marca de sus propietarios; este proyecto no está afiliado a ellos ni cuenta con su respaldo.

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Primeros pasos con OpenI2Pd

[English](../user-guide/getting-started.md) · Español · [Русский](../ru/README.md) · [简体中文](../zh-Hans/README.md)

OpenI2Pd conecta tus aplicaciones a la red I2P. Cada aplicación necesita su propia configuración. Los enlaces a las guías detalladas llevan a la documentación en inglés.

## Instalación y arranque

Consulta la [guía de instalación](../user-guide/install.md) para elegir un paquete de OpenI2Pd para tu sistema. Incluye el cliente de terminal si se distribuye por separado. Comprueba la conexión a Internet y la hora del equipo.

Si has instalado un servicio, sigue las [instrucciones de tu sistema](../service-management.md). En Linux con la unidad de systemd del proyecto, ejecuta `sudo systemctl start i2pd.service` y comprueba con `systemctl status i2pd.service` que está activo. Si administras el servicio, abre la consola con `sudo -u i2pd i2pd-tui --service --lang es`.

Para uso personal en Linux u OpenBSD sin servicio activo, ejecuta `i2pd --foreground --log=stdout`. Verás los mensajes de arranque. En otro terminal de la misma cuenta, ejecuta `i2pd-tui --lang es`. En Windows, abre `i2pd.exe` y después `i2pd-tui.exe --lang es` con la misma cuenta. Nunca compartas un directorio de datos entre dos instancias activas.

## Comprobar la conexión

En la [interfaz de terminal](../user-guide/terminal-interface.md), pulsa `1` para ver el estado, `0` para ver las conexiones y `3` para consultar los túneles. El primer arranque puede tardar mientras se descargan los registros iniciales de otros routers. Pulsa `?` para obtener ayuda.

Cuando haya conexiones y túneles, configura el proxy HTTP de un perfil independiente del navegador con la dirección `127.0.0.1` y el puerto `4444`. Si has modificado la sección `[httpproxy]` de [i2pd.conf](../user-guide/configuration.md), utiliza los valores configurados. Abre una página HTTP de confianza con dominio `.i2p`. Al terminar, restaura la configuración anterior del navegador.

Pulsa `q` para salir de la consola. El router sigue en marcha. Para detenerlo, usa `Ctrl+C` en el terminal del proceso en primer plano, `sudo systemctl stop i2pd.service` con systemd o `s` en la vista de estado de Windows. El cierre ordenado puede tardar varios minutos.

## Android y descargas

En [Android](../user-guide/android.md) 10 o posterior, comprueba el origen, la firma y la suma de comprobación del APK para tu dispositivo. Completa la configuración inicial e inicia el router desde el panel principal. Comprueba el estado en el panel o en la notificación. Salir de la aplicación puede dejar el servicio activo.

En Android, abre Torrents. En el ordenador, [configura una sesión](../user-guide/torrents.md) en `tunnels.conf`, reinicia el router y pulsa `4`. En la lista, usa `a` para añadir un enlace magnet, `A` para importar un archivo `.torrent` por su ruta absoluta y `p` para pausar o reanudar. Las transferencias solo usan I2P y pueden compartir partes verificadas durante la descarga.

## Cambiar el puerto del proxy

Guarda una copia privada de `i2pd.conf`. En la sección `[httpproxy]`, cambia `port` por un puerto libre, por ejemplo `port = 4445`. Mantén `address = 127.0.0.1`. Reinicia el router y actualiza el puerto del navegador. Si falla el arranque, restaura la copia y el puerto anterior en el navegador.

## Conservar los archivos

En Android, elige una carpeta dedicada para las descargas. Al cambiar de carpeta, los archivos anteriores permanecen en la original. En la consola de escritorio, pulsa `d` para retirar un torrent y conservar los datos. La opción `D` solicita borrar también los archivos.

## Si algo falla

- Si la consola no conecta, comprueba la cuenta y el directorio de datos. Usa `--service` para las rutas del servicio.
- Si no hay túneles, pulsa `6` y revisa los mensajes de arranque, el reloj y la conexión a Internet.
- Si una descarga se detiene, comprueba que haya pares en I2P y espacio libre. En Android, vuelve a conceder acceso a la carpeta original sin borrar los datos.

Consulta la [guía de resolución de problemas](../user-guide/troubleshooting.md) antes de compartir registros. Elimina las claves y los identificadores personales.

# Fase 1.2 — Conectividad LTE y recuperación AT

## Alcance y decisiones

`NetworkService` administra SIM, registro celular, attach de paquetes y contexto PDP por separado. `ONLINE` significa que la SIM está lista, LTE está registrado, el packet domain está attached, el CID 1 existe y está activo, y `AT+CGPADDR=1` devolvió una IP válida. **No demuestra que exista acceso a Internet**; esa verificación requerirá un servicio HTTP/sonda de aplicación en una iteración posterior.

El servicio consulta `AT+CGDCONT?` y conserva el CID/APN existente. Si el CID 1 no está definido, informa `DISCONNECTED` y no crea ni reemplaza contexto alguno. Solo emite `AT+CGACT=1,1` cuando el contexto existente está inactivo. Si el packet domain aparece detached con registro LTE, intenta `AT+CGATT=1` una vez por ciclo de recuperación.

Los comandos se basan en el manual SIM7500/SIM7600 de SIMCom, publicado en su [página oficial del SIM7600](https://en.simcom.com/product/SIM7600.html). La forma y los campos de `AT+CSQ`, `AT+CEREG`, `AT+CGATT`, `AT+CGDCONT`, `AT+CGACT`, `AT+CGPADDR`, `AT+CPSI` y `AT+COPS` corresponden a ese conjunto de comandos; el [manual V3.00 consultable](https://robu-prod-media.s3.ap-south-1.amazonaws.com/uploads/2022/04/SIM7500_SIM7600_Series_AT_Command_Manual_V3.00.pdf) documenta sus respuestas. La respuesta de `AT+CSQ` usa `99` para RSSI desconocido; para los valores 0–31 se aplica `dBm = -113 + 2 × CSQ`. También se manejan los valores extendidos SIMCom 100–191 cuando aparecen.

## Timeouts vistos en la primera ejecución

La causa raíz de los dos timeouts iniciales de `AT+CGPADDR=1` y `AT+CGPS?` no quedó demostrada. Un riesgo concreto del driver anterior era que descartaba todos los bytes UART pendientes antes de cada comando. Eso podía eliminar respuestas tardías o URC y dejar la sesión desincronizada; por sí solo no prueba por qué el primer comando tardó más de 2500 ms y los siguientes respondieron en 15–24 ms. El servicio conserva esos timeouts por operación y registra resultados para medir el próximo arranque.

Después de timeout en una consulta, `AtSession` no envía inmediatamente otro comando: espera una ventana de silencio limitada, conserva URC recibidos, descarta líneas de la transacción vencida, exige una prueba `AT` válida y vuelve a esperar silencio. Si la sincronización no puede confirmarse, informa `COMMUNICATION_LOST`. Solo consultas incluidas en una lista blanca pueden reintentarse, como máximo una vez. No se reinicia el módem por un timeout aislado.

La activación `AT+CGACT=1,1` es una escritura con resultado incierto si excede su timeout: el timeout inicial no significa que el módem haya cancelado la operación. La sesión conserva su parser y reserva el canal por hasta 60 s adicionales, procesa URC y espera la respuesta terminal sin enviar sondas ni repetir la escritura. Al recibir respuesta terminal consulta `AT+CGACT?` para verificar el estado real. Si vence la ventana, deja la sesión desincronizada y la siguiente consulta requiere recuperación; para esa primera sonda `AT` exige eco, evitando aceptar un `OK` huérfano como respuesta de la sonda. Si el módem no devuelve eco, el firmware prefiere `COMMUNICATION_LOST` antes que atribuir una respuesta ambigua. La ventana de 60 s es una política acotada del firmware: el manual SIMCom describe la respuesta terminal de `CGACT`, pero no establece un máximo garantizado de latencia. Se eligió porque la unidad observada superó 10 s; su adecuación necesita más evidencia física.

Los URC siguen clasificándose durante transacciones y resincronización. Los logs omiten cargas URC, campos de ubicación de `+CEREG`/`+CPSI` y otros datos que no son necesarios para observar el estado. El driver usa un bloqueo atómico de entrada para rechazar transacciones concurrentes con `BUSY`.

## Máquina de estados

`INITIALIZING → CHECKING_SIM → REGISTERING → CHECKING_PDP → [ACTIVATING_PDP] → ONLINE`.

Los fallos conducen a `SIM_UNAVAILABLE`, `NO_COVERAGE`, `DISCONNECTED` o `RECOVERING`, con backoff exponencial de 2 a 60 segundos. La verificación de LTE/PDP se repite cada 30 segundos; CSQ, CPSI y operador se consultan cada 120 segundos. El operador es informativo: un `ERROR` de `AT+COPS?` no lleva a desconectar el PDP.

Todos los comandos de red tienen un plazo finito. Valores por defecto: 2500 ms para consultas generales, 3500 ms para operador, 10000 ms para el timeout inicial de activación PDP y 12000 ms para attach. Activación tiene un ciclo adicional de hasta 60000 ms esperando respuesta terminal, no un reintento. La resincronización usa una ventana de silencio de 250 ms, hasta 1800 ms de drenaje, una sonda `AT` de 900 ms y hasta dos intentos.

El estado de conectividad incluye disponibilidad PDP, estado de verificación, última confirmación y antigüedad. Una verificación rutinaria conserva disponibilidad confirmada hasta evidencia de desregistro, detach, PDP inactivo, dirección inválida o pérdida de comunicación; la confirmación caduca a los 120 s. La pérdida de comunicación invalida el estado como desconocido. `internet=not-tested` permanece explícito: una IP asignada no prueba acceso a Internet. `AT+COPS?` representa operador de servicio; `AT+CSPN?` consulta una etiqueta opcional del proveedor de SIM; el APN se lee desde `AT+CGDCONT?`. Ninguno reconfigura selección de red ni APN. Se observó `AT&T` en COPS junto con `internet.itelcel.com` en CID 1; esto no justifica cambiar el APN.

Los registros incluyen uptime monotónico en milisegundos (reinicia al arrancar), duración de transacciones, timeouts, recuperaciones y contador de activaciones PDP. El sondeo interno durante activación pendiente ocurre cada 250 ms sin enviar comandos AT. DEBUG conserva el detalle.

## Compilar y ejecutar pruebas

Las pruebas emplean Unity y fakes de `IAtTransport` e `IModemCommand`; no requieren hardware ni simulan resultados como si fueran datos reales. Desde PowerShell en Windows:

```powershell
cd C:\workspace\LILYGO
pio test -e native -vvv
pio run -e lilygo_sim7600
```

Para validar en la placa, cargar manualmente y observar los registros:

```powershell
pio run -e lilygo_sim7600 -t upload
pio device monitor -b 115200
```

No se carga automáticamente. Revisar `SIM=READY`, `LTE=HOME` o `LTE=ROAMING`, `packet=attached`, `PDP=available`, una IP válida y `internet=not-tested`. Si la activación excede 10 s, confirmar que no se envíe otra escritura `AT+CGACT=1,1` antes de `AT+CGACT?`. Durante la verificación periódica, `PDP=available` debe persistir con `verification=IN_PROGRESS` hasta que la última confirmación supere 120 s. `serving-operator=AT&T` y `APN=internet.itelcel.com` pueden coexistir; no cambiar APN ni selección de operador. La advertencia esptool de 41.01 MHz normalizada a 40 MHz ya se observó junto con carga y verificación exitosas; esta fase no modifica esa configuración.

## Límites de validación

La suite nativa puede verificar parsers, límites, tiempos simulados, reintentos, exclusión de transacciones, respuestas tardías y transiciones de estado. No puede demostrar cobertura real, latencias de radio, comportamiento del firmware `LE20B04SIM7600G22`, ni acceso público a Internet. El consumo de RAM/Flash debe leerse en la salida de `pio run` para esta revisión; las cifras de Fase 1.1 no se extrapolan a este cambio.

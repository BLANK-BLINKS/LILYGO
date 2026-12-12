# LILYGO firmware — fase 1.1

Base modular C++ para ESP32-WROVER con módem SIM7600G-H. La configuración de placa sigue los datos de hardware validados en este proyecto y la familia de ejemplos/documentación del [repositorio oficial LilyGo Modem Series](https://github.com/Xinyuan-LilyGO/LilyGo-Modem-Series).

## Compilar y probar

Requiere PlatformIO Core. El entorno `lilygo_sim7600` fija `espressif32@6.12.0`, la versión usada actualmente en la configuración oficial LilyGo consultada, y toma el framework Arduino suministrado por esa plataforma. La compatibilidad de compilación de este proyecto queda pendiente de ejecutar en un entorno con PlatformIO.

```sh
pio run -e lilygo_sim7600
pio test -e native
```

El entorno nativo usa Unity y reporta cada caso por nombre. La suite cubre parsers AT/URC, errores, respuestas fragmentadas y multilínea, eco del comando, respuesta inesperada, identificadores enmascarados y límites de buffer.

## Carga y logs

La carga es manual y requiere conectar la placa:

```sh
pio run -e lilygo_sim7600 -t upload
pio device monitor -b 115200
```

El firmware inicializa Serial1 en RX GPIO 26 / TX GPIO 27 a 115200. Primero pregunta `AT`; solo si no recibe respuesta pulsa PWRKEY. Las consultas diagnósticas son de lectura. No se envía `AT&F`, no se configura el APN, y no se transmiten coordenadas. Los logs contienen operaciones y respuestas; no se consultan IMEI, IMSI ni ICCID.

## Estructura

- `include/config`: pines y ajustes
- `include/logging`, `src/logging`: logger
- `include/modem`, `src/modem`: propietario de UART y parser AT/URC
- `include/diagnostics`, `src/diagnostics`: consultas de estado
- `include/app`, `src/app`: orquestación
- `test/test_native`: pruebas de parsers sin placa

## Diagnóstico implementado

Consulta información de chip, heap, flash, modelo/versión del módem, estado SIM, señal, registro LTE, contextos APN existentes (lectura `AT+CGDCONT?`), APN de referencia de firmware, dirección PDP y estado GPS. El APN solo se lee del módem y no se fuerza sobre él. Los valores reportados por el módem se muestran como respuestas recibidas; la validación física de este firmware está pendiente.

## Límites de esta fase

HTTP, GPS autónomo, persistencia, Deep Sleep y OTA quedan para iteraciones futuras. La batería 18650 y este firmware aún deben validarse físicamente mediante logs capturados. No subir firmware automáticamente.

La arquitectura LTE, el tratamiento de activaciones PDP tardías, la caducidad del estado conocido y las limitaciones de validación de la Fase 1.2.1 están descritas en [FASE_1_2_NETWORK.md](FASE_1_2_NETWORK.md).

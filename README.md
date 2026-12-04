# Nodo de telemetría seguro: CoAP, API REST y AWS IoT Core con ESP32

**Materia:** Internet de las Cosas · Tema 4 · ITSOEH
**Docente:** Mtro. Saúl Isaí Soto Ortiz
**Equipo:** Irving Maldonado Olguin · María Guadalupe Gress Ugarte · Alejandro Cruz Martínez · Brayan Hernández Martínez

## 1. Introducción

Un aula o laboratorio necesita conocer su temperatura, humedad e iluminación y reaccionar cuando salen de rango. El reto no es medir, sino **entregar el dato a quien lo necesita** de forma ligera, ordenada y segura, aun cuando la red falla.

Este repositorio construye **un solo nodo de telemetría** con ESP32 y lo hace evolucionar en tres fases:

| Fase | Integración | Qué resuelve |
| --- | --- | --- |
| 1 | **CoAP** sobre UDP en la red local | Entregar lecturas con el mínimo consumo de recursos |
| 2 | **API REST** generada por el propio ESP32 (HTTP + JSON) | Integrarse con navegadores, scripts y tableros; alarma, red de 3 nodos y envío a la nube con búfer |
| 3 | **AWS IoT Core** con MQTT sobre TLS y autenticación mutua (mTLS) | Llevar la telemetría a internet cifrada y autenticada |

Las tres fases comparten la misma capa de percepción (sensores y actuadores); lo que cambia es cómo se entregan los datos y cuánta seguridad tiene cada entrega.

![Arquitectura general](docs/arquitectura_general.png)

## 2. Archivos del repositorio

| Carpeta | Contenido |
| --- | --- |
| `fase1_coap/` | Servidor CoAP (`ESP32_Coap.ino`), scripts `aiocoap` (`pruebas_coap.py`, `led.py`) y resultados |
| `fase2_api_rest/reto1_alarma_umbrales/` | API REST + alarma con umbrales en NVS e histéresis, cliente de pruebas |
| `fase2_api_rest/reto2_red_3_nodos/` | Token `X-API-Key`, un sketch por nodo, `tablero.py` (3 nodos en paralelo), cliente y ejemplos curl |
| `fase2_api_rest/reto3_nube_buffer/` | Telemetría a ThingSpeak con búfer fuera de línea (store-and-forward) |
| `fase3_aws_iot/` | Sketch MQTT con mTLS, plantillas `credenciales.ejemplo.h` y `certificados.ejemplo.h`, política, regla SQL y `cliente_aws.py` |
| `docs/` | Diagramas, esquemas de conexión y capturas de evidencia |

> **Seguridad:** no se suben contraseñas de Wi-Fi, API keys de ThingSpeak, `credenciales.h` ni `certificados.h` rellenos, ni claves privadas (`.gitignore`). Para replicar, copia las plantillas `.ejemplo.h` y rellénalas en tu computadora.

## 3. Materiales

| Componente | Uso |
| --- | --- |
| ESP32-C3 SuperMini | Nodo principal (fases 1, 2 y 3) |
| 2 × Heltec WiFi LoRa 32 V3 (ESP32-S3) | Nodos 1 y 2 de la red del Reto 2 (solo Wi-Fi) |
| 3 × DHT11 (módulo de 3 pines) | Temperatura y humedad |
| Módulo LDR de 3 pines (LM393, salida DO) | Luz / oscuridad |
| LED + resistencia de 220 Ω | Actuador controlado por CoAP, la API y la nube |
| Buzzer activo + LED rojo | Actuador de la alarma automática |
| Protoboard, cables Dupont, cable USB de datos | Montaje |

**Software:** Arduino IDE 2 con el core *esp32* de Espressif 3.3; librerías CoAP simple library, DHT sensor library (Adafruit), ArduinoJson 7, PubSubClient. Python 3 con `aiocoap`, `requests` y `paho-mqtt`. Cuentas gratuitas de ThingSpeak y AWS.

## 4. Esquema de funcionamiento y conexiones

| Señal | ESP32-C3 | Heltec V3 |
| --- | --- | --- |
| DHT11 DATA | GPIO 4 | GPIO 4 |
| Módulo LDR DO | GPIO 3 | (GPIO 5 si se usa) |
| LED + 220 Ω | GPIO 6 | GPIO 6 |
| Buzzer + LED de alarma | GPIO 7 | GPIO 7 |
| VCC sensores | 3V3 | 3V3 (no `Ve`) |

- El ESP32-C3 no tiene GPIO 15 ni 34; se evitan los pines de arranque 2, 8 y 9 y los de memoria flash 12–17.
- El módulo LDR se alimenta con **3V3**: su salida DO sube al voltaje del módulo y el C3 solo tolera 3.3 V.
- Esquemas por nodo: `docs/Reto2_Nodo1_Heltec_V3.png`, `docs/Reto2_Nodo2_Heltec_V3.png`, `docs/Reto2_Nodo3_ESP32-C3.png`.

![Arquitectura general](docs/arquitectura_general.png)

**Flujo de un dato en cada fase.** La lectura siempre nace igual: el ESP32 lee el DHT11 (y el LDR) por GPIO. Lo que cambia es el camino:

- **Fase 1 · CoAP:** un cliente en la PC (`aiocoap`) envía un datagrama UDP `GET /sensor` al puerto 5683; el ESP32 responde en el mismo ACK con el texto `Temp: … C, Hum: … %`. El dato nunca sale de la red local y nadie más lo recibe.
- **Fase 2 · API REST:** el tablero en Python o `curl` abre una conexión TCP al puerto 80, envía `GET /api/sensores` con su `X-API-Key` y recibe un JSON. En el Reto 3 el propio nodo empuja las lecturas a ThingSpeak por HTTPS y las guarda en un búfer mientras no hay red.
- **Fase 3 · AWS IoT Core:** el nodo publica un JSON cada 10 s en `esp32/<Thing>/telemetria` por MQTT sobre TLS (puerto 8883). El broker de AWS lo entrega a quien esté suscrito (MQTT Test Client, una regla que genera alertas) y los comandos regresan por `esp32/<Thing>/comandos` o por el Device Shadow.

## 5. Configuración del entorno

1. Instalar Arduino IDE 2 y, en el Gestor de tarjetas, **esp32 de Espressif Systems**.
2. Instalar las librerías: CoAP simple library, DHT sensor library, ArduinoJson, PubSubClient.
3. Placa: **ESP32C3 Dev Module** con **USB CDC On Boot: Enabled**, o **Heltec WiFi LoRa 32(V3)** para las Heltec.
4. Python: `pip install aiocoap requests paho-mqtt`.
5. Todas las placas y la PC en la misma red Wi-Fi de **2.4 GHz** (para la fase 3, con salida a internet: NTP y puerto 8883).
6. En cada sketch, poner el SSID y la contraseña de tu red; en la fase 3, copiar las plantillas `.ejemplo.h` como `credenciales.h` y `certificados.h`.

---

## 6. Fase 1 · Telemetría ligera con CoAP

### 6.1 Marco teórico

CoAP (*Constrained Application Protocol*, RFC 7252) replica el modelo de recursos de HTTP (GET, POST sobre rutas) pero viaja sobre **UDP**, puerto **5683**, con una cabecera fija de **4 bytes** y sin establecer conexión. Los mensajes confirmables (**CON**) reciben un acuse (**ACK**) que trae la respuesta; los códigos imitan a HTTP: `2.05 Content`, `4.04 Not Found`.

**Por qué sirve en dispositivos limitados:** no abre conexión (no hay *handshake* de tres vías ni cierre), así que cada consulta son solo dos datagramas; la cabecera mide 4 bytes, frente a los cientos de bytes de cabeceras HTTP; el servidor no guarda estado de conexiones, lo que ahorra RAM; y un nodo con batería puede enviar, recibir el ACK y volver a dormir. La fiabilidad no la da el transporte: la decide cada mensaje (CON con ACK y retransmisión, o NON sin confirmación). A cambio, sin DTLS no hay cifrado ni autenticación.

### 6.2 Recursos del servidor

| Recurso | Método | Respuesta |
| --- | --- | --- |
| `/sensor` | GET | `2.05 Content` · `Temp: 20.3 C, Hum: 47 %` (DHT11); `5.03` si el sensor no responde |
| `/led` | POST (payload `ON` / `OFF`) | `2.05 Content` · `Estado: OK desde ESP32 CoAP Server (LED ON)` |
| ruta inexistente | GET | `4.04 Not Found` |

### 6.3 Código explicado

- `responder()`: toda respuesta devuelve el **Token** de la petición; sin él, `aiocoap` la descarta.
- `callback_led()`: copia el payload, compara con `ON`/`OFF` y actúa sobre el pin del LED.
- `callback_sensor()`: responde con la última lectura válida del DHT11, o `5.03` si no hay una reciente.
- `loop()`: `coap.loop()` y, cada 2 s con `millis()`, `leerDHT()`; sin `delay()`, para atender cada datagrama en cuanto llega.

### 6.4 Pruebas con evidencias

| Prueba | Resultado | Tiempo |
| --- | --- | --- |
| P1 · GET /sensor | `2.05 Content` · `Temp: 20.3 C, Hum: 47 %` | 200.6 ms |
| P2 · POST /led ON | `2.05 Content` · LED encendido | 5.9 ms |
| P3 · GET /temperatura | `4.04` (petición 16 B, respuesta 7 B) | 4.3 ms |
| P4 · GET /sensor ×5 | 5 respuestas correctas con la lectura real | 21.9 · 6.5 · 5.4 · 10.7 · 5.2 ms |

Wireshark mostró **16 paquetes = 8 pares CON → ACK**.

![Wireshark con filtro coap](docs/capturas/Fig02_Fase1_Wireshark_coap.png)

*Wireshark: cada CON tiene su ACK con el mismo Message ID y Token; la ruta inexistente recibe 4.04 sin Token.*

![Salida de pruebas_coap.py](docs/capturas/Fig03_Fase1_pruebas_coap_DHT11.png)

*Salida de `pruebas_coap.py` con el DHT11 real.*

![LED controlado por CoAP](docs/capturas/Fig04_Fase1_led_CoAP_fisico.png)

*`led.py OFF/ON` y el LED físico encendido.*

### 6.5 Retos

- **LED real desde `/led`:** ✅ funcionando. *Qué falló:* las respuestas no llegaban al cliente porque el servidor respondía sin el Token; se resolvió devolviendo `packet.token`. P3 se armó byte a byte por UDP porque la librería responde el 4.04 sin Token.
- **Leer un sensor real** (`ESP32_Coap_DHT11/`): `/sensor` ya entrega la lectura del DHT11 (GPIO 4). El sensor se lee cada 2 s en `loop()` y el callback responde con la última lectura válida, en 4–22 ms; si no hay lectura válida reciente responde `5.03 Service Unavailable`. **Qué falló:** el LED estaba en GPIO 4, el pin del DHT11, y se movió a GPIO 6 (el mismo de las fases 2 y 3); la primera prueba dio timeout porque la PC estaba en otra red. Evidencias: `docs/capturas/Fig02_Fase1_Wireshark_coap.png`, `Fig03_Fase1_pruebas_coap_DHT11.png`, `Fig04_Fase1_led_CoAP_fisico.png`.

### 6.6 Solución de problemas

| Síntoma | Causa | Solución |
| --- | --- | --- |
| El cliente no recibe respuestas aunque el ESP32 sí ve la petición | Respuesta sin Token | Devolver `packet.token` en `sendResponse` |
| Timeout en el cliente | PC y ESP32 en redes distintas o firewall bloqueando UDP 5683 | Misma red de 2.4 GHz; permitir UDP 5683 |

### 6.7 Preguntas de análisis

1. **¿Por qué CoAP puede usar UDP si UDP no garantiza la entrega?** Porque la fiabilidad la aporta CoAP cuando hace falta: un mensaje CON exige un ACK y, si no llega, el cliente retransmite con el mismo Message ID para que el servidor detecte duplicados. Los mensajes NON se envían sin confirmación.
2. **¿La respuesta de `/sensor` fue un ACK separado o *piggyback*?** *Piggyback*: un solo ACK con el código 2.05 y el payload. La librería responde dentro del mismo callback.
3. **¿Qué campo empareja respuesta y petición?** El **Message ID** (ACK ↔ CON) y el **Token** (respuesta ↔ petición). En Wireshark, por ejemplo, MID 5954 y TKN `a6` aparecen en la petición y en su respuesta.
4. **Tamaño frente a HTTP:** la petición `GET /sensor` ocupa 55 B en el aire (13 B de CoAP) y la respuesta 75 B (33 B de CoAP: cabecera, Token, formato, marcador y `Temp: 20.3 C, Hum: 47 %`). Una respuesta HTTP mínima suma 150–300 B solo de cabeceras, más el *handshake* y cierre de TCP.
5. **Bomba de riego con batería que reporta cada minuto: ¿CON o NON?** NON para la humedad (si se pierde una, la siguiente llega en 60 s y el nodo duerme sin esperar ACK); CON para la orden de encender o apagar la bomba.
6. **Riesgo de CoAP sin DTLS:** todo viaja en texto plano y sin autenticación; cualquiera en la red puede leer las lecturas en Wireshark o enviar `POST /led OFF`. Mitigación: DTLS u OSCORE y una red IoT separada.

---

## 7. Fase 2 · API REST generada por el ESP32

### 7.1 Marco teórico

La fase 2 entrega **los mismos datos** de la capa de percepción, pero el ESP32 genera su propia **API REST** con la librería `WebServer`: atiende peticiones **HTTP sobre TCP (puerto 80)** y responde **JSON**, el formato que cualquier navegador, script o aplicación entiende sin librerías especiales. El costo frente a CoAP es mayor: cada petición abre una conexión TCP y lleva cabeceras HTTP.

### 7.2 Endpoints y códigos de estado

| Método | Ruta | Respuesta |
| --- | --- | --- |
| GET | `/api` | Índice de la API (abierto) |
| GET | `/api/estado` | IP, RSSI, memoria libre, uptime, placa |
| GET | `/api/sensores` | Temperatura, humedad, luz, LED, estado de la alarma |
| GET | `/api/historial` | Últimas 10 lecturas (una cada 10 s) |
| POST | `/api/led` | `{"led":true}` enciende el LED |
| GET / POST | `/api/umbrales` | Leer / guardar umbrales en NVS |
| GET / DELETE | `/api/eventos` | Lista / borra eventos de alarma |
| GET | `/api/nube` | Estado del envío a ThingSpeak |

**200** correcto · **400** JSON inválido o campo fuera de rango · **401** sin token o token inválido · **404** ruta inexistente · **503** sensor no disponible.

### 7.3 Código explicado

- `enviarJSON()`: todas las respuestas salen por aquí, con `application/json` y un código explícito.
- `leerSensores()`: lee el DHT una vez; si falla devuelve `false` y el handler responde **503** en lugar de inventar un dato.
- `loop()`: `server.handleClient()` siempre; temporización con `millis()`, nunca con `delay()`.

### 7.4 Reto 1 · Alarma con umbrales persistentes (`reto1_alarma_umbrales/`)

**Proceso:** `POST /api/umbrales` guarda `temp_max`, `humedad_min` y `luz_min` en **NVS** (librería Preferences). El nodo revisa sus sensores cada 2 s; al cruzar un umbral enciende el buzzer y el LED rojo (GPIO 7) y registra el evento en `/api/eventos`. Con **histéresis**, la alarma se activa en 19 °C y se apaga hasta bajar a 17 °C, para que no parpadee.

**Resultados:** configuración 200; los 4 casos inválidos respondieron 400 sin cambiar nada; al calentar el DHT11 sonó la alarma (`temp_max activada`); tras reiniciar con RST, `GET /api/umbrales` devolvió los mismos valores.

**Qué falló y cómo se resolvió:** los pines originales (GPIO 15 y 34) no existen en el C3 y se reasignaron. El módulo LDR es de 3 pines con LM393 (solo luz/oscuridad) y entrega HIGH con luz; el buzzer sonaba desde el arranque hasta que se agregó `LDR_DO_CON_LUZ`. Con 16.8 °C en el salón, el umbral de 30 °C era inalcanzable y se bajó a 19 °C.

### 7.5 Reto 2 · Red de 3 nodos con tablero (`reto2_red_3_nodos/`)

**Proceso:** cada ruta exige el encabezado `X-API-Key`; `proteger()` envuelve a cada handler y responde **401** si falta o no coincide (`server.collectHeaders()` es necesaria). Un mismo sketch sirve para la ESP32-C3 y las Heltec V3: detecta el chip y elige los pines; tres líneas (`CON_DHT`, `TIPO_DHT`, `CON_LDR`) dicen qué sensores tiene cada placa y un sensor ausente se reporta como `null`. `tablero.py` usa **un hilo por nodo**, con `timeout` de **3 s**, y el hilo principal solo dibuja la tabla.

| Nodo | Placa | Sensores | IP |
| --- | --- | --- | --- |
| esp32-mesa-01 | Heltec V3 | DHT11 | 10.253.229.171 |
| esp32-mesa-02 | Heltec V3 | DHT11 | 10.253.229.218 |
| esp32-mesa-03 | ESP32-C3 | DHT11 + LDR | 10.253.229.241 |

**Resultados:** `curl` sin token y con token falso → 401; con token → 200 en 0.03–0.2 s. Los 3 nodos EN LINEA en el tablero; al desconectar uno pasó a SIN CONEXION con su dato desactualizado mientras los otros seguían; al reconectarlo, REINCORPORADO. Todo quedó en `lecturas.csv`.

**Qué falló y cómo se resolvió:** con el Monitor Serie cerrado, cada `Serial.print` del C3 esperaba al USB y la API tardaba 4 s (más que el timeout); se resolvió con `Serial.setTxTimeoutMs(0)`. Las Heltec no conectaban porque el hotspot estaba apagado y la PC en otra red de 5 GHz. El DHT11 del C3 se desoldó y un módulo KY-015 de repuesto no funcionó; se diagnosticó intercambiando con un sensor que sí funcionaba.

### 7.6 Reto 3 · Telemetría con búfer fuera de línea (`reto3_nube_buffer/`)

**Proceso:** cada 30 s una lectura recibe un **ID** creciente (guardado en NVS) y su **hora UTC** por NTP, entra a un **búfer circular de 60** (30 min sin red) y solo sale cuando **ThingSpeak responde 202**. El envío usa *bulk update* (hasta 30 lecturas, en orden, con su `created_at` original). Antes de enviar se consulta el último ID en la nube (Field 4) para no duplicar. Con lecturas pendientes, el búfer también se copia en NVS.

**Resultados:** los IDs 17–19, tomados sin Wi-Fi, llegaron con su hora original y llenaron el hueco. En la caída de 2 minutos con la versión final, los IDs 33–48 llegaron completos, en orden y sin repetidos.

**Qué falló y cómo se resolvió:** el sketch esperaba el Wi-Fi para siempre (se limitó a 20 s); ThingSpeak respondía **429** por escribir antes de 15 s (se dejaron 16 s entre envíos); se perdieron los IDs 24–28 porque la placa se reinició con el búfer solo en RAM (se agregó la copia en NVS); y se evitó subir el último dato como nuevo cuando el DHT11 deja de responder.

### 7.7 Preguntas de análisis

1. **¿Por qué JSON y no texto plano?** Cualquier lenguaje lo interpreta con una línea (`response.json()`), los campos tienen nombre y se pueden agregar nuevos sin romper a los clientes; un sensor ausente se distingue con `null`.
2. **¿Por qué importan los códigos de estado?** El cliente sabe qué pasó sin leer el cuerpo: 200 bien, 400 dato inválido, 401 sin permiso, 404 ruta inexistente, 503 sensor caído. El tablero usa esos códigos para marcar EN LINEA, TOKEN INVALIDO o SENSOR FALLA.
3. **¿Por qué `millis()` y no `delay()` en `loop()`?** Con `delay()` el servidor deja de atender peticiones mientras espera; con `millis()` se revisa el tiempo y `server.handleClient()` corre en cada vuelta.
4. **¿El token `X-API-Key` hace segura la API?** Solo frente a un uso casual: viaja en texto plano por HTTP y cualquiera en la red lo puede leer. Para protegerlo se necesita HTTPS (o, como en la fase 3, TLS con certificados).
5. **Sondeo frente a empuje:** el tablero pregunta cada 5 s aunque nada cambie (sondeo). En el Reto 3 el nodo empuja sus lecturas a la nube, y en la fase 3 el broker MQTT las reparte a todos los suscriptores sin que pregunten.

> Nota: estas respuestas cubren los puntos centrales de la práctica; compárenlas con las preguntas del PDF del docente antes de entregar.

### 7.8 Evidencias

![curl con token 200](docs/capturas/Fig05_Fase2_curl_con_token_200.png)

*`GET /api/sensores` con `X-API-Key`: 200 y JSON.*

![curl sin token 401](docs/capturas/Fig08_Fase2_curl_sin_token_401.png)

*Sin token: 401 Unauthorized.*

![Alarma y umbrales en NVS](docs/capturas/Fig06_Fase2_alarma_y_umbrales_NVS.png)

*Reto 1: evento de alarma y umbrales conservados tras el reinicio.*

![Tablero de 3 nodos](docs/capturas/Fig07_Fase2_tablero_completo.png)

*Reto 2: nodo caído (SIN CONEXION) y sensor sin lectura (SENSOR FALLA).*

![ThingSpeak sin hueco](docs/capturas/Fig09_Fase2_ThingSpeak_hueco_lleno.png)

*Reto 3: ThingSpeak sin hueco durante 2 min sin Wi-Fi (IDs 340 → 354) y las lecturas #349–#352 enviadas desde el búfer.*

---

## 8. Fase 3 · Telemetría segura en AWS IoT Core con mTLS

### 8.1 Marco teórico

- **MQTT:** publicar/suscribir a través de un *broker* (AWS IoT Core); emisor y receptor nunca se conocen, solo los *topics*.
- **TLS:** cifra el canal y el cliente valida el certificado del servidor.
- **mTLS:** además, el servidor exige un **certificado X.509** al dispositivo y este demuestra que posee la **clave privada**. No hay contraseñas.
- **Política:** documento JSON adjunto al certificado que define qué puede hacer el nodo (`iot:Connect`, `iot:Publish`, `iot:Subscribe`, `iot:Receive`) y sobre qué recursos.
- **NTP antes que TLS:** sin hora correcta, el certificado de AWS parece "aún no válido" y el handshake falla con `rc=-2`.

### 8.2 Configuración en AWS (región us-east-2)

1. **Thing:** Objetos → Crear un solo objeto → `ESP32_Mesa_03`.
2. **Certificado:** generar automáticamente; descargar certificado, clave privada y Amazon Root CA 1 (fuera del repositorio).
3. **Política** `Politica_ESP32_Lab` (archivo `politica_aws_iot.json`), adjunta al certificado. **La versión activa debe ser la correcta** (Seguridad → Políticas → Versiones).
4. **Endpoint:** Configuraciones de dominio → `iot:Data-ATS`.
5. En la carpeta del sketch: copiar `credenciales.ejemplo.h` → `credenciales.h` y `certificados.ejemplo.h` → `certificados.h`, y rellenarlos.

La política usa `${iot:Connection.Thing.ThingName}`: cada nodo solo puede usar su Client ID y sus topics `esp32/<Thing>/…` y `$aws/things/<Thing>/shadow/*`.

### 8.3 Código explicado (`ESP32_AWS_IoT/ESP32_AWS_IoT.ino`)

- `sincronizarHora()`: NTP en UTC antes de conectar.
- `conectarAWS()`: `setCACert`, `setCertificate`, `setPrivateKey`; Client ID = nombre del Thing; búfer MQTT de 1024 bytes (el documento del shadow no cabe en 512).
- `alRecibirComando()`: `ON`/`OFF` en `esp32/<Thing>/comandos` controlan el LED (GPIO 6); los topics del shadow van a `alRecibirShadow()`.
- `publicarTelemetria()`: JSON cada 10 s en `esp32/<Thing>/telemetria`.
- `loop()`: reconexión no bloqueante cada 5 s.

### 8.4 Pruebas con evidencias

| Prueba | Resultado | Evidencia |
| --- | --- | --- |
| P1 · mTLS | Wi-Fi, NTP y `¡Conexión mTLS establecida!` | [ver](docs/capturas/Fig11_Fase3_P1_Monitor_mTLS.png) |
| P2 · Telemetría | JSON cada 10 s en el MQTT Test Client (contador 102 → 105) | [ver](docs/capturas/Fig12_Fase3_P2_TestClient_telemetria.png) |
| P3 · Comandos | `ON`/`OFF` desde la consola; LED físico y `"led":true` | [ver](docs/capturas/Fig_Fase3_P3_Monitor_comandos.png), [ver](docs/capturas/Fig_Fase3_P3_Telemetria_led_true.png), [ver](docs/capturas/Fig_Fase3_P3_Foto_LED_encendido.png) |
| P4 · Cliente Python | Conecta con el mismo certificado; script y placa se expulsan (un Client ID, una sesión) | [ver](docs/capturas/Fig_Fase3_P4_Cliente_Python.png), [ver](docs/capturas/Fig_Fase3_P4_Monitor_reconexiones.png) |
| P5 · Negativa | Client ID `Invasor` rechazado; publicar en `esp32/ESP32_Mesa_01/...` corta la sesión | [ver](docs/capturas/Fig_Fase3_P5a_ClientID_ajeno_rechazado.png), [ver](docs/capturas/Fig_Fase3_P5b_topic_ajeno_rechazado.png) |

### 8.5 Retos

- **Reto 1 · DHT real:** `USAR_DHT 1`; la temperatura pasó de ~42 °C (chip) a ~22 °C reales y apareció `humedad_pct`. Solo cambió de dónde salen los datos en `publicarTelemetria()`; topic, conexión y política no cambiaron.
- **Reto 2 · Regla con alerta:** regla `alerta_temperatura_mesa03` (`regla_alerta_temperatura.sql`) que republica en `esp32/ESP32_Mesa_03/alertas` cuando `temperatura_c > 24`. Al calentar el sensor llegaron alertas con 24.5–29.5 °C.
- **Reto 3 · Device Shadow:** al conectar, el nodo pide `shadow/get`, aplica `desired.led` y reporta `reported.led`; escucha `update/delta`. Con la placa apagada se puso `desired.led = true`; al encenderla, el LED se prendió solo y reportó `true`.

### Evidencias de la fase 3

![Política adjunta al certificado](docs/capturas/Fig10_Fase3_Certificado_politica_adjunta.png)

*Política `Politica_ESP32_Lab` adjunta al certificado del nodo.*

![P1 conexión mTLS](docs/capturas/Fig11_Fase3_P1_Monitor_mTLS.png)

*P1: Wi-Fi, hora NTP y `¡Conexión mTLS establecida!`.*

![P2 telemetría](docs/capturas/Fig12_Fase3_P2_TestClient_telemetria.png)

*P2: telemetría cada 10 s en el MQTT Test Client.*

![LED encendido desde AWS](docs/capturas/Fig_Fase3_P3_LED_fisico_AWS.png)

*P3: LED físico encendido con un comando desde la consola de AWS.*

![Reto 1 DHT11](docs/capturas/Fig_Fase3_Reto1_DHT11_TestClient.png)

*Reto 1: telemetría con temperatura y humedad reales del DHT11.*

![Reto 2 alertas](docs/capturas/Fig_Fase3_Reto2_Alertas_recibidas.png)

*Reto 2: la regla republica alertas cuando `temperatura_c > 24` ([regla en la consola](docs/capturas/Fig_Fase3_Reto2_Regla_consola.png)).*

![Reto 3 shadow](docs/capturas/Fig_Fase3_Reto3_Shadow_aplicado_al_arrancar.png)

*Reto 3: al arrancar, el nodo aplica `desired.led = true` del Device Shadow ([shadow antes de encender](docs/capturas/Fig_Fase3_Reto3_Shadow_antes_desired_true.png)).*

### 8.6 Solución de problemas (lo que nos pasó)

| Síntoma | Causa | Solución |
| --- | --- | --- |
| No compila: `getLastSSLError` | Cambió de nombre en el core ESP32 3.x | Usar `lastError()` |
| Puntos infinitos en "Conectando al Wi-Fi" | Hotspot apagado | Red de 2.4 GHz con internet |
| El cliente Python se desconecta cada segundo | Comparte Client ID con la placa **y** la versión activa de la política no permitía suscribirse a telemetría ni publicar comandos | Probar cada acción por separado; activar la versión correcta de la política |
| El shadow no responde | Aún no existía: AWS responde en `shadow/get/rejected` | Suscribirse a `get/rejected` y crearlo |
| Faltan líneas en el Monitor Serie | Búfer de salida lleno en el arranque | `Serial.setTxBufferSize(4096)` |
| `rc=-4` al conectar | Corte pasajero de la red | La reconexión no bloqueante lo recupera a los 5 s |

### 8.7 Preguntas de análisis

1. **HTTPS vs mTLS:** en HTTPS solo el servidor presenta certificado; con mTLS el nodo también, así que nadie puede suplantarlo sin su clave privada.
2. **NTP:** la ESP32 valida la ventana de validez del certificado contra su reloj; si marca 1970 el certificado parece inválido y el error es un `rc=-2` genérico.
3. **Certificado publicado:** borrarlo del repositorio no sirve (quedó en el historial y en copias); hay que desactivar y revocar el certificado en AWS y generar otro.
4. **Variable de política:** `${iot:Connection.Thing.ThingName}` se sustituye por el Thing dueño del certificado; requiere que el certificado esté adjunto al Thing y la política al certificado.
5. **P4:** AWS admite una sesión por Client ID; en producción la PC tendría su propia identidad (otro Thing con su certificado y su política) o usaría la consola o reglas.
6. **QoS:** QoS 0 basta para telemetría que se repite cada 10 s; para comandos como `OFF` de un actuador conviene QoS 1 para garantizar la entrega.

---

## 9. Integración de las tres fases

| Característica | CoAP | API REST | MQTT con mTLS |
| --- | --- | --- | --- |
| Modelo | Petición/respuesta | Petición/respuesta | Publicar/suscribir vía broker |
| Transporte | UDP | TCP | TCP + TLS |
| Puerto | 5683 | 80 (ThingSpeak: 443) | 8883 |
| Formato | Texto plano | JSON | JSON |
| Seguridad | Ninguna | Token `X-API-Key` sin cifrar | Cifrado TLS + certificados X.509 + política |
| Recursos | Muy bajo: cabecera de 4 B, sin conexión | Medio: conexión TCP y cabeceras HTTP | Alto al conectar (NTP, handshake); bajo al publicar |
| Alcance | Red local | Red local (y nube vía HTTPS) | Internet |

**Cuándo conviene cada uno:** CoAP para sensores con batería en una red local; la API REST para integrarse con navegadores, scripts y tableros sin instalar nada; MQTT con mTLS cuando los datos salen a internet o llegan a muchos consumidores con identidad garantizada.

## 10. Resultados

| Medida | CoAP | API REST | AWS IoT Core |
| --- | --- | --- | --- |
| Tiempo de respuesta | 4.3–21.9 ms con el DHT11 real (primera: 200.6 ms) | 0.03–0.2 s (4.2 s antes de la corrección del Serial) | Conexión inicial de varios segundos; luego telemetría exacta cada 10 s y respuesta inmediata a comandos |
| Tamaño del mensaje | Petición 16 B · respuesta 7 B | ~187 B de cuerpo + cabeceras HTTP | 149 B de JSON dentro de una sesión TLS persistente |
| Fiabilidad | 8 pares CON → ACK sin pérdidas | Nodo caído detectado en 3–8 s y reincorporado; store-and-forward sin huecos ni duplicados (IDs 33–48) | QoS 0; contadores consecutivos; reconexión automática tras `rc=-4` |

![Comparación de las tres fases](docs/capturas/Fig23_Comparacion_tres_fases.png)

*La misma lectura del nodo entregada de tres formas: (a) CoAP en texto plano, (b) API REST en JSON con token, (c) telemetría MQTT en AWS IoT Core.*

**Análisis:** ninguna fase sustituye a las otras. CoAP es el más rápido y ligero (respuestas de 4–22 ms y mensajes de decenas de bytes), pero viaja sin cifrar y solo en la red local. La API REST es la más fácil de consumir desde cualquier herramienta y, con el búfer del Reto 3, no pierde datos aunque falle la red, pero su token viaja en texto plano. AWS IoT Core es la más costosa al conectar (NTP y *handshake* mTLS), pero es la única que cifra, autentica al dispositivo y llega a internet.

## 11. Trabajos de mejora

- Usar la opción **Observe** de CoAP en lugar de sondeo.
- Servir la API REST por **HTTPS** para que el token no viaje en texto plano.
- Guardar el búfer del Reto 3 en **LittleFS** para que soporte más horas sin red.
- Publicar los comandos MQTT con **QoS 1** y dar a la PC su **propia identidad** en AWS.
- Un solo firmware que atienda CoAP, la API REST y MQTT al mismo tiempo.
- Un tablero web en lugar de la consola de Python.

## 12. Referencias

1. Z. Shelby, K. Hartke y C. Bormann, "The Constrained Application Protocol (CoAP)," IETF, RFC 7252, jun. 2014.
2. A. Banks y R. Gupta, Eds., "MQTT Version 3.1.1," OASIS Standard, oct. 2014.
3. R. Fielding, M. Nottingham y J. Reschke, Eds., "HTTP Semantics," IETF, RFC 9110, jun. 2022.
4. E. Rescorla, "The Transport Layer Security (TLS) Protocol Version 1.3," IETF, RFC 8446, ago. 2018.
5. Amazon Web Services, "AWS IoT Core Developer Guide." [En línea]. Disponible: https://docs.aws.amazon.com/iot/latest/developerguide/
6. D. Cooper et al., "Internet X.509 Public Key Infrastructure Certificate and CRL Profile," IETF, RFC 5280, may. 2008.
7. MathWorks, "Bulk-Write JSON Data," ThingSpeak Documentation. [En línea]. Disponible: https://www.mathworks.com/help/thingspeak/bulkwritejsondata.html
8. S. I. Soto Ortiz, prácticas de laboratorio de API REST y AWS IoT Core con ESP32, ITSOEH, 2026. [En línea]. Disponible: https://github.com/ssoto123

---

## 13. Conclusiones

Integrar en un solo nodo un protocolo ligero, una API propia y telemetría segura en la nube resultó viable con un ESP32 de bajo costo. Cada fase dejó una carencia (datos sin cifrar, token visible, pérdida de datos sin red) que la siguiente tuvo que resolver.

**Irving Maldonado Olguin.** Trabajar la API REST me mostró que exponer datos es fácil, pero hacerlo bien exige más: validar cada petición, responder el código de estado correcto y no inventar un dato cuando el sensor falla. Los retos me obligaron a pensar en lo que pasa cuando algo sale mal: un nodo caído, una red sin Wi-Fi o una placa que se reinicia. Lo que más me enseñó fue un error pequeño: imprimir en el puerto serie hacía tardar cuatro segundos cada respuesta. Integrar CoAP, REST y AWS en un mismo nodo sí es viable con un ESP32, siempre que cada capa se diseñe pensando en sus fallas y no solo en el caso feliz.

**María Guadalupe Gress Ugarte.** CoAP me pareció la forma más directa de sacar datos de un dispositivo pequeño: una petición de 16 bytes y una respuesta de 7 son suficientes, sin conexión previa. Al mismo tiempo, el detalle del Token que aiocoap exigía me enseñó que un protocolo ligero también tiene reglas estrictas. Su gran límite es la seguridad: viaja sin cifrar y cualquiera en la red lo puede leer. Por eso veo viable integrarlo junto con las otras capas: CoAP para la red local y los sensores con batería, y un canal seguro como MQTT con mTLS cuando los datos salen a internet.

**Alejandro Cruz Martínez.** La fase de AWS IoT Core cambió mi idea de seguridad: no basta con decir que una conexión es segura, hay que probarlo. Con la prueba negativa vimos que AWS rechaza un Client ID ajeno y corta la sesión al publicar en el topic de otro equipo. También aprendí que la configuración importa tanto como el código: una versión vieja de la política activa bastó para que el cliente fuera expulsado sin un mensaje claro. Integrar telemetría segura en el mismo nodo es viable, aunque cuesta más al conectar (hora NTP, handshake TLS, certificados); a cambio, los datos quedan cifrados y cada nodo solo puede actuar sobre lo suyo.

**Brayan Hernández Martínez.** Ver las tres prácticas como un solo proyecto fue lo más valioso: el mismo nodo, con los mismos sensores, entrega sus datos de tres formas distintas, y cada una resuelve una carencia de la anterior. La comparación nos dejó claro que no hay un protocolo mejor en todo: CoAP gana en ligereza, la API REST en facilidad de integración y MQTT con mTLS en seguridad y alcance. Integrarlos en un nodo IoT es viable y útil, siempre que se elija cada uno según el escenario y se documente bien el proceso para que otros puedan repetirlo.


---

> ⚠️ **Seguridad:** nunca suban `credenciales.h` / `certificados.h` rellenos, claves privadas (`*.key`), contraseñas de Wi-Fi ni API keys de ThingSpeak.

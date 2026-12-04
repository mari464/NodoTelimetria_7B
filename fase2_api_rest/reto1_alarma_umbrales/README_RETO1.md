# Reto 1 — Alarma automática con umbrales que sobreviven al reinicio

Construido sobre la API de la práctica (`API_REST_ESP32.ino`): mismos sensores,
mismos endpoints y mismo JSON, más la vigilancia automática.

## Archivos

| Archivo | Qué hace |
| --- | --- |
| `Reto1_Alarma_Umbrales.ino` | Sketch: API original + umbrales en NVS + buzzer/relé + eventos + histéresis |
| `cliente_reto1.py` | Cliente Python para configurar, verificar tras reinicio, monitorear y probar errores |
| `ejemplos_curl_reto1.txt` | Los mismos consumos con curl |

## Conexiones (ESP32-C3 + DHT11)

El ESP32-C3 solo tiene GPIO 0–21, así que los pines de la práctica original (15 y 34)
no existen. Este sketch usa:

```
DHT11             ESP32-C3
  VCC    ------   3V3
  GND    ------   GND
  DATA   ------   GPIO 4   (si es el sensor suelto de 4 patas, pon 10 kΩ de DATA a 3V3;
                            el módulo de 3 pines ya la trae)

MÓDULO LDR (3 pines, LM393)   ESP32-C3
  DO     ------   GPIO 3
  GND    ------   GND
  VCC    ------   3V3   (¡no a 5V!)

LED               ESP32-C3
  ánodo  ------   GPIO 6 (con resistencia de 220 Ω)
  cátodo ------   GND

BUZZER ACTIVO     ESP32-C3
  +  ----------   GPIO 7
  -  ----------   GND

o bien MÓDULO RELÉ
  IN  ---------   GPIO 7
  VCC ---------   5V
  GND ---------   GND
```

- **No uses GPIO 2, 8 ni 9** (deciden cómo arranca el chip) ni **12–17** (memoria flash).
- **Alimenta el módulo LDR con 3V3, no con 5V.** Su salida DO tiene una resistencia
  pull-up al VCC del módulo; con 5V, GPIO 3 recibiría 5 V y el C3 solo tolera 3.3 V.

### Sobre el módulo LDR de 3 pines

Tu módulo tiene un comparador LM393: la salida **DO** solo dice "hay luz" (LOW, se
enciende el LED `DO-LED`) o "está oscuro" (HIGH). El potenciómetro azul fija ese
punto de corte. Por eso el sketch usa `#define LDR_DIGITAL 1` y `luz_pct` vale
**100 o 0**, no un porcentaje intermedio.

- El umbral `luz_min` sigue funcionando: con cualquier valor entre 1 y 94, la alarma
  se activa cuando está oscuro y se apaga cuando vuelve la luz.
- Para la demo, gira el potenciómetro hasta que el `DO-LED` apenas encienda con la
  luz del salón; luego tapa el LDR con el dedo.
- Si consigues el módulo de **4 pines** (con `AO`) o usas un LDR suelto con divisor
  de 10 kΩ, conecta AO a GPIO 3 y cambia a `#define LDR_DIGITAL 0` para tener 0–100 %.
  GPIO 3 es ADC1, que sigue leyendo bien con el Wi-Fi encendido (el ADC2 no).
- Si tu relé se activa con LOW, cambia `ALARMA_ON` a `LOW` y `ALARMA_OFF` a `HIGH`.
- Un buzzer **pasivo** necesita `tone()`; usa uno **activo** (suena con solo darle voltaje).

### Configuración en Arduino IDE

- Placa: **ESP32C3 Dev Module** (o la de tu modelo, p. ej. "Nologo ESP32C3 Super Mini").
- **USB CDC On Boot: Enabled**. Sin esto, el Monitor Serie no muestra nada en placas
  que se conectan por el USB nativo del C3 (como la SuperMini).
- Si se queda en `Conectando a Wi-Fi....`, descomenta `WiFi.setTxPower(WIFI_POWER_8_5dBm);`
  en `setup()`: es un problema conocido de antena en las SuperMini.

### Sobre el DHT11

Mide 0–50 °C (±2 °C, en enteros) y 20–90 % de humedad (±5 %). Por eso la histéresis
de humedad es de 5 %, y para la demostración conviene un `temp_max` solo 2–3 °C
arriba de la temperatura ambiente: el DHT11 tarda en reaccionar al calor de la mano.

## Endpoints nuevos

| Método | Ruta | Descripción |
| --- | --- | --- |
| GET | `/api/umbrales` | Umbrales actuales (leídos de NVS) e histéresis |
| POST | `/api/umbrales` | `{"temp_max":30,"humedad_min":40,"luz_min":20}` — uno, dos o los tres campos |
| GET | `/api/eventos` | Eventos: `umbral`, `tipo` (activada/normalizada), `valor`, `limite`, `uptime_s` |
| DELETE | `/api/eventos` | Limpia la lista |

`/api/sensores` y `/api/estado` incluyen ahora un objeto `alarma` con el estado del
actuador y de cada umbral. Códigos: **200** OK, **400** JSON inválido / tipo
incorrecto / fuera de rango (no se guarda nada si un campo falla).

## Lógica de la alarma (histéresis)

| Umbral | Se activa | Se apaga |
| --- | --- | --- |
| `temp_max` | T ≥ temp_max | T ≤ temp_max − 2.0 °C |
| `humedad_min` | H ≤ humedad_min | H ≥ humedad_min + 5 % |
| `luz_min` | Luz ≤ luz_min | Luz ≥ luz_min + 5 % |

Cada umbral tiene su propio estado; el actuador suena si **cualquiera** está activo.
La ESP32 lee los sensores cada 2 s en `loop()` sin `delay()`, así que vigila aunque
nadie consulte la API. Los eventos se guardan en un búfer circular de 30 en RAM.

## Cómo probar (y grabar la evidencia)

1. Pon tu Wi-Fi y `NOMBRE_NODO` en el sketch; cárgalo y anota la IP.
2. Cambia `BASE` en `cliente_reto1.py`.
3. `python cliente_reto1.py configurar` — envía los umbrales y los lee de vuelta.
   Truco para la demo: usa `temp_max` 1–2 °C arriba de la temperatura ambiente.
4. `python cliente_reto1.py monitor` — calienta el DHT11 con la mano o secadora:
   suena el buzzer y aparece `EVENTO ... temp_max activada`. Al enfriarse por
   debajo de `temp_max − 2`, se apaga y aparece `normalizada`.
5. **Reinicia la ESP32** (botón EN o desconecta USB). En el Monitor Serie verás
   `[UMBRALES cargados de NVS al arrancar] ...` con tus valores.
6. `python cliente_reto1.py verificar` — `uptime_s` bajo (sí reinició) y los
   umbrales iguales a los configurados.
7. `python cliente_reto1.py errores` — muestra los 400.

## Párrafo obligatorio: qué falló y cómo lo resolví

Al adaptar la práctica a mi ESP32-C3 con DHT11, lo primero que falló fueron los
pines: el C3 no tiene GPIO 15 ni 34, así que moví el DHT11 a GPIO 4, el LDR a GPIO 3
y el buzzer a GPIO 7, evitando los pines de arranque 2, 8 y 9. Mi sensor de luz
resultó ser un módulo de 3 pines con comparador LM393, que solo entrega luz/oscuro
por la salida DO; cambié el código a lectura digital y lo alimenté con 3.3 V para no
meter 5 V al pin. Al probarlo, el buzzer sonaba desde el arranque aunque hubiera
luz: consultando `/api/sensores` vi que `luz_pct` marcaba 0, y descubrí que mi
módulo pone DO en HIGH con luz, al revés de lo que suponía el código, así que agregué
`LDR_DO_CON_LUZ` para invertirlo. También el LED rojo se apagaba cuando debía
encenderse porque estaba mal conectado; lo dejé en paralelo con el buzzer en GPIO 7,
con la pata larga hacia el pin. En el cliente de Python, la IP que pedía con
`input()` fallaba porque `requests` necesita el `http://`; lo corregí y ahora la IP
se guarda en un archivo. Finalmente, con 16.8 °C en el salón el umbral de 30 °C era
imposible de alcanzar con la mano, así que lo bajé a 19 °C, y aprendí que el puerto
COM no deja subir código mientras el Monitor Serie está abierto.

## Nota sobre el código original

En `handleHistorial()` del sketch de la práctica, el bucle recorre las posiciones
`0..histTotal-1`, pero las lecturas nuevas se guardan al **final** del arreglo
(`historial[9]`). Mientras hay menos de 10 lecturas, el endpoint devuelve ceros.
En este sketch el bucle recorre `10-histTotal..9`.

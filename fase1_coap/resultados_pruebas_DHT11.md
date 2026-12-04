# Resultados de pruebas CoAP — servidor 10.253.229.241

## P1 — GET /sensor
- Código: `2.05 Content`  |  Payload: `Temp: 20.3 C, Hum: 47 %`  |  Tiempo: 200.6 ms

## P2 — POST /led (payload ON)
- Código: `2.05 Content`  |  Payload: `Estado: OK desde ESP32 CoAP Server (LED ON)`  |  Tiempo: 5.9 ms
- Revisa el Monitor Serie: debe decir `Payload recibido: ON`

## P3 — GET /temperatura (ruta inexistente)
- Código: `4.04`  (esperado 4.04 Not Found)  |  Tiempo: 4.3 ms
- Petición (16 bytes): `40 01 72 44 bb 74 65 6d 70 65 72 61 74 75 72 61`
- Respuesta (7 bytes): `60 84 72 44 c2 ff ff`

## P4 — GET /sensor x5
| # | Payload | Tiempo (ms) |
|---|---|---|
| 1 | Temp: 20.3 C, Hum: 47 % | 21.9 |
| 2 | Temp: 20.3 C, Hum: 47 % | 6.5 |
| 3 | Temp: 20.3 C, Hum: 47 % | 5.4 |
| 4 | Temp: 20.3 C, Hum: 47 % | 10.7 |
| 5 | Temp: 20.3 C, Hum: 47 % | 5.2 |

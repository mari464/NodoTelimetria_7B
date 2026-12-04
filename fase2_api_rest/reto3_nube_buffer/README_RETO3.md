# Reto 3 — Telemetría a ThingSpeak con búfer offline (store-and-forward)

Una sola placa. El sketch `Reto3_Nube_Buffer/Reto3_Nube_Buffer.ino` incluye todo lo de los
Retos 1 y 2 (alarma, umbrales en NVS, token `X-API-Key`) y agrega el envío a la nube.

## Cómo funciona

| Pieza | Qué hace |
| --- | --- |
| Lectura cada 30 s | Temperatura, humedad, luz, un **ID único** (contador guardado en NVS, no se repite aunque la placa se reinicie) y la **hora real UTC** por NTP. |
| Búfer circular | 60 lecturas (30 minutos sin red). Cada lectura entra primero al búfer. |
| Envío | Con Wi-Fi, el búfer se vacía **en orden** con el *bulk update* de ThingSpeak. Cada lectura lleva su `created_at` original, así el hueco se llena en su lugar de la gráfica. |
| Confirmación | Una lectura sale del búfer solo cuando ThingSpeak responde 202 (recibido). |
| Sin duplicados | Antes de cada envío la placa pregunta a ThingSpeak el último ID guardado (Field 4) y descarta del búfer lo que ya está en la nube. |
| Sin Wi-Fi | La placa sigue midiendo y reintenta conectarse cada 15 s sin bloquear la API. |
| `GET /api/nube` | Estado: Wi-Fi, hora, lecturas pendientes con sus IDs, enviadas, duplicadas descartadas y último error. Pide el token, como las demás rutas. |

## 1. Crear el canal en ThingSpeak

1. Crea una cuenta gratuita en https://thingspeak.mathworks.com (cuenta MathWorks).
2. **Channels → My Channels → New Channel**. Nombre: `Reto 3 IoT - esp32-mesa-03`.
3. Activa 4 campos con estos nombres:
   - Field 1: `Temperatura`
   - Field 2: `Humedad`
   - Field 3: `Luz`
   - Field 4: `ID lectura`
4. **Save Channel**.
5. Copia de la parte superior el **Channel ID** (un número).
6. En la pestaña **API Keys** copia la **Write API Key** y una **Read API Key**.

## 2. Configurar el sketch

En `Reto3_Nube_Buffer.ino`, cerca de la línea 80:

```cpp
const unsigned long TS_CHANNEL_ID = 0;              // <-- Channel ID
const char* TS_WRITE_KEY = "TU_WRITE_API_KEY";      // <-- Write API Key
const char* TS_READ_KEY  = "TU_READ_API_KEY";       // <-- Read API Key
```

Sube el sketch con el Monitor Serie cerrado y luego ábrelo. Debes ver:

```
Conectado a la red
[NTP] hora: 2026-11-25T05:10:03Z
[NUBE] ThingSpeak configurado. Siguiente ID de lectura: 1
...
[NUBE] lectura #1 guardada en bufer (1 pendientes)
[NUBE] enviadas 1 lecturas en orden (#1 a #1). Quedan 0
```

La hora del Monitor Serie está en UTC (6 horas más que la hora del centro de México);
ThingSpeak la muestra en la zona que tengas en tu cuenta (**Account → My Profile → Time Zone**).

## 3. Prueba de la caída de Wi-Fi (evidencia obligatoria)

1. Deja la placa enviando 2–3 minutos y abre la vista **Private View** del canal: aparecen
   puntos cada 30 s en las gráficas de temperatura y humedad.
2. **Apaga el hotspot / router durante 2 minutos.** No desconectes la placa: el búfer está en RAM.
   En el Monitor Serie:
   ```
   [WIFI] se perdio la conexion: las lecturas se guardan en el bufer
   [NUBE] lectura #9 guardada en bufer (1 pendientes)  <- SIN WI-FI
   [NUBE] lectura #10 guardada en bufer (2 pendientes)  <- SIN WI-FI
   ...
   ```
3. Vuelve a encender el hotspot:
   ```
   [WIFI] reconectado (10.253.229.241). Se vaciara el bufer
   [NUBE] enviadas 4 lecturas en orden (#9 a #12). Quedan 0
   ```
4. Recarga la gráfica de ThingSpeak: **el hueco de 2 minutos se llenó** con puntos cada 30 s,
   con su hora original.
5. **Sin duplicados:** en el canal, **Data Import / Export → Export → Download** (CSV). La
   columna `field4` (ID lectura) va 1, 2, 3… sin repetirse ni saltarse.

También puedes ver el estado sin Monitor Serie (desde la PC, con el token):

```powershell
curl.exe -H "X-API-Key: iot-mesa03-2026" http://10.253.229.241/api/nube
```

## Notas

- ThingSpeak gratuito acepta una escritura cada 15 s; la placa respeta ese límite (un envío
  cada 16 s como máximo, con hasta 30 lecturas por envío).
- La placa necesita Wi-Fi con internet al arrancar para tomar la hora por NTP. Si arranca sin
  red, sigue midiendo y calcula la hora de esas lecturas cuando por fin se sincroniza.
- El certificado HTTPS no se valida (`setInsecure()`), suficiente para el laboratorio.

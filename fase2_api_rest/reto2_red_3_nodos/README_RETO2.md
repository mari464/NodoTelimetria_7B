# Reto 2 — Red de 3 nodos con tablero en Python que aguanta un nodo caído

## Archivos

| Archivo | Qué hace |
| --- | --- |
| `Reto2_Nodo_API_Key/Reto2_Nodo_API_Key.ino` | Sketch del Reto 1 + token: todas las rutas exigen `X-API-Key` (401 si falta o es inválida). Solo `GET /api` queda abierto. |
| `tablero.py` | Tablero: 3 nodos en paralelo (un hilo por nodo), timeout de 3 s, marca caídos, conserva su última lectura como desactualizada, los reincorpora y guarda todo en `lecturas.csv`. |
| `cliente_api.py` | El cliente de la práctica, ahora con el token (y una petición sin token que debe dar 401). |
| `ejemplos_curl.txt` | Los mismos consumos con curl y el token, incluido el `curl` sin token que da 401. |

## Hardware

Nada nuevo: tres veces el mismo nodo de la práctica (DHT11 en GPIO 4, módulo LDR en
GPIO 3, LED en GPIO 6; el buzzer del Reto 1 puede quedarse en GPIO 7).

## Preparar las 3 placas

En el sketch, cambia en cada placa:

```cpp
const char* NOMBRE_NODO = "esp32-mesa-01";   // -02, -03
const char* API_KEY     = "iot-mesa01-2026"; // puede ser igual o distinta en cada una
```

Súbelo y anota la IP de cada placa en el Monitor Serie. Las 3 placas y la PC deben estar
en la misma red Wi-Fi de 2.4 GHz.

## Correr el tablero

```powershell
pip install requests
python tablero.py
```

La primera vez pregunta nombre, IP y `X-API-Key` de cada nodo y lo guarda en `nodos.json`.
Para cambiarlos: `python tablero.py --config`.

Estados que muestra cada nodo:

| Estado | Significa |
| --- | --- |
| EN LINEA | Respondió 200 en menos de 3 s |
| SIN CONEXION | Timeout de 3 s o no se pudo conectar. Sus datos se quedan en amarillo con “hace N s DESACTUALIZADA” |
| TOKEN INVALIDO | La placa respondió 401: revisa la `api_key` en `nodos.json` |
| SENSOR FALLA | La placa respondió 503 (el DHT11 no leyó) |

## Evidencia obligatoria

1. **Nodo caído a la mitad:** con el tablero corriendo y los 3 nodos EN LINEA,
   desconecta el USB de una placa. En 3–8 s pasa a SIN CONEXION, su última lectura queda
   en amarillo y los otros dos siguen actualizándose. Reconéctala: aparece
   `REINCORPORADO (estuvo fuera N s)`.
2. **curl sin token → 401:**
   ```powershell
   curl.exe -i http://<IP>/api/sensores
   ```
   Debe responder `HTTP/1.1 401 Unauthorized` con `{"error":"falta el encabezado X-API-Key"}`.
3. **CSV:** abre `lecturas.csv` en Excel: fecha, hora, nodo, estado y valores; el hueco del
   nodo caído aparece como filas `sin_conexion`.

## Nota

Con este firmware, `cliente_reto1.py` del Reto 1 recibe 401 porque no manda el token.

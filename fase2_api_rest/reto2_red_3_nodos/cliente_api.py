# cliente_api.py - Consume la API de la ESP32 (version Reto 2, con token)
import requests, time

BASE = "http://192.168.1.50"      # <-- la IP de TU placa
API_KEY = "iot-mesa03-2026"       # <-- la misma API_KEY del sketch

# El token viaja en el encabezado X-API-Key de TODAS las peticiones.
# Una Session lo agrega sola a cada GET/POST.
s = requests.Session()
s.headers["X-API-Key"] = API_KEY

# GET: leer sensores y procesar el JSON como diccionario
r = s.get(BASE + "/api/sensores", timeout=5)
print("Codigo:", r.status_code)        # esperado: 200
datos = r.json()
print("Temperatura:", datos["temperatura_c"], "C")
print("Luz:", datos["luz_pct"], "%")

# POST: actuar sobre el LED enviando un diccionario,
# requests lo convierte a JSON automaticamente
r = s.post(BASE + "/api/led", json={"led": True}, timeout=5)
print("LED:", r.json())

# Sin token: la API debe responder 401
r = requests.get(BASE + "/api/sensores", timeout=5)
print("Sin token:", r.status_code, r.json())   # esperado: 401

# Monitoreo: 5 lecturas, una cada 5 segundos
for i in range(5):
    d = s.get(BASE + "/api/sensores", timeout=5).json()
    print(i, d["temperatura_c"], d["humedad_pct"], d["luz_pct"])
    time.sleep(5)

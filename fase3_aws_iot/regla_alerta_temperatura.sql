-- Regla de AWS IoT: alerta_temperatura_mesa03 (SQL 2016-03-23)
-- Accion: "Volver a publicar en un tema de AWS IoT" -> esp32/ESP32_Mesa_03/alertas
SELECT dispositivo, temperatura_c, humedad_pct, contador,
       'Temperatura alta' AS alerta,
       timestamp() AS ts
FROM 'esp32/ESP32_Mesa_03/telemetria'
WHERE temperatura_c > 24

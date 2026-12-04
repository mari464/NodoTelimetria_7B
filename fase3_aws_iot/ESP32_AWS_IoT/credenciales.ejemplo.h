// ============================================================================
//  credenciales.h  —  PLANTILLA: reemplaza los valores entre comillas.
// ----------------------------------------------------------------------------
//  Este archivo SÍ se puede compartir una vez que quites tu contraseña Wi-Fi:
//  el endpoint y el nombre del Thing no son secretos. La contraseña de tu red
//  y, sobre todo, la CLAVE PRIVADA (certificados.h) jamás se publican.
// ============================================================================
#pragma once

// --- Red Wi-Fi (solo redes de 2.4 GHz: la ESP32 no ve las de 5 GHz) --------
#define WIFI_SSID     "NOMBRE_DE_TU_RED"
#define WIFI_PASSWORD "CONTRASENA_DE_TU_RED"

// --- AWS IoT Core -----------------------------------------------------------
// El endpoint es la "dirección" del broker MQTT de TU cuenta y TU región.
// Se obtiene en la consola de AWS IoT Core, en Settings (o en Domain
// configurations -> iot:Data-ATS -> Domain name). Termina siempre en
// ".amazonaws.com" y contiene "-ats.iot.<region>".
#define AWS_ENDPOINT  "xxxxxxxxxxxxxx-ats.iot.us-east-2.amazonaws.com"

// --- Identidad del dispositivo ----------------------------------------------
// El nombre EXACTO del Thing que creaste en AWS IoT Core, sin espacios.
// Convención del laboratorio: ESP32_Mesa_## (ejemplo: ESP32_Mesa_03).
// Debe coincidir letra por letra: se usa como Client ID de MQTT y la
// política de seguridad solo permite trabajar bajo este nombre.
#define THING_NAME    "ESP32_Mesa_03"

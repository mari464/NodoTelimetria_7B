// ============================================================================
//  certificados.h  —  PLANTILLA: pega aquí TUS tres archivos de AWS.
// ----------------------------------------------------------------------------
//  Al crear el Thing, AWS te dejó descargar tres archivos. Pega el contenido
//  COMPLETO de cada uno entre las marcas BEGIN/END que le corresponden:
//
//    AWS_CA_RAIZ          <- AmazonRootCA1.pem        (la autoridad de Amazon)
//    AWS_CERT_DISPOSITIVO <- *-certificate.pem.crt    (tu certificado público)
//    AWS_CLAVE_PRIVADA    <- *-private.pem.key        (tu clave: ¡SECRETA!)
//
//  *** ADVERTENCIA ***
//  La clave privada es la identidad de tu dispositivo. Si la subes a un
//  repositorio público, queda comprometida para siempre: cualquiera podrá
//  conectarse a AWS haciéndose pasar por tu ESP32 y el certificado deberá
//  desactivarse y regenerarse. Este archivo, YA RELLENO, no se comparte:
//  está en la lista de .gitignore del repositorio a propósito.
// ============================================================================
#pragma once

// --- 1. Autoridad certificadora raíz de Amazon (AmazonRootCA1.pem) ----------
static const char AWS_CA_RAIZ[] = R"EOF(
-----BEGIN CERTIFICATE-----
PEGA_AQUI_EL_CONTENIDO_DE_AmazonRootCA1.pem
-----END CERTIFICATE-----
)EOF";

// --- 2. Certificado del dispositivo (xxxx-certificate.pem.crt) --------------
static const char AWS_CERT_DISPOSITIVO[] = R"EOF(
-----BEGIN CERTIFICATE-----
PEGA_AQUI_EL_CONTENIDO_DE_TU_CERTIFICADO
-----END CERTIFICATE-----
)EOF";

// --- 3. Clave privada del dispositivo (xxxx-private.pem.key) -----------------
static const char AWS_CLAVE_PRIVADA[] = R"EOF(
-----BEGIN RSA PRIVATE KEY-----
PEGA_AQUI_TU_CLAVE_PRIVADA_Y_NO_LA_COMPARTAS_CON_NADIE
-----END RSA PRIVATE KEY-----
)EOF";

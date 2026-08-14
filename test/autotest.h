#pragma once

#include "mcp2515.h"

// ============================================================================
//  Autotest de comunicación MCP2515 <-> Raspberry Pi.
//
//  Lógica compartida entre los binarios de prueba (obj/test_spi,
//  obj/test_loopback, obj/test_bus) y el menú del emulador (opción 8).
//
//  ownsBcm2835: true  -> la prueba inicializa y cierra bcm2835 por sí misma
//                        (binarios independientes).
//                false -> bcm2835 ya está inicializado (emulador): no se
//                        inicializa ni se cierra al terminar.
// ============================================================================

// Verifica el enlace SPI: reset, registros, BIT MODIFY y pin INT.
bool autotestSpi(bool ownsBcm2835);

// Verifica TX/RX en modo loopback interno sobre una instancia ya inicializada.
// Al terminar restaura el modo normal.
bool autotestLoopback(MCP2515& can);

// Verifica la comunicación CAN entre dos módulos (crea sus propias
// instancias: CE0 -> módulo A, CE1 -> módulo B).
// Si ownsBcm2835 es false (emulador), usa beginExisting()/endLight() para
// no cerrar bcm2835 globalmente y no romper las demás instancias.
bool autotestBus(bool ownsBcm2835 = true);

// Ejecuta las tres pruebas en orden; devuelve true si todas pasan.
bool autotestRun(MCP2515& can, bool ownsBcm2835);

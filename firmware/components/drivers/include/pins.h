#ifndef PINS_H
#define PINS_H

/* Firebeetle-ESP32 wiring by GPIO number (README "Parts and wiring"); the thermistor is ADC1 channel 0 (GPIO36) */
enum { PIN_OVERTEMP = 13, PIN_VALVE = 25, PIN_FUEL_LEVEL = 26, PIN_UMBILICAL = 27 };

/* 3V3 rail feeding the thermistor divider */
enum { BOARD_SUPPLY_MV = 3300 };

#endif

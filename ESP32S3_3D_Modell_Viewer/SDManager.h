#pragma once

#include <Wire.h>
#include <XPowersLib.h>
#include <SD_MMC.h>

class SDManager {
private:
	XPowersAXP2101 _pm;
	const uint8_t _pcaAddr = 0x43;

	bool initPowerAndExpander() {
		Wire.begin(15, 14);
		delay(50);
		
		if (!_pm.begin(Wire, AXP2101_SLAVE_ADDRESS, 15, 14)) {
			return false;
		}

		_pm.enableALDO1();
		_pm.enableALDO2();
		_pm.enableALDO3();
		_pm.enableALDO4();
		delay(50);

		// PCA9557 I/O-Expander konfigurieren (exakt wie im funktionierenden Test)
		Wire.beginTransmission(_pcaAddr);
		Wire.write(0x03);
		Wire.endTransmission(false);
		Wire.requestFrom(_pcaAddr, (uint8_t)1);
		uint8_t configReg = Wire.read();
		configReg &= ~(1 << 7);
		
		Wire.beginTransmission(_pcaAddr);
		Wire.write(0x03);
		Wire.write(configReg);
		Wire.endTransmission();

		Wire.beginTransmission(_pcaAddr);
		Wire.write(0x01);
		Wire.endTransmission(false);
		Wire.requestFrom(_pcaAddr, (uint8_t)1);
		uint8_t outputReg = Wire.read();
		outputReg &= ~(1 << 7); // EXIO7 auf LOW (SD aktivieren)
		
		Wire.beginTransmission(_pcaAddr);
		Wire.write(0x01);
		Wire.write(outputReg);
		Wire.endTransmission();

		delay(100);
		return true;
	}

public:
	bool begin() {
		delay(200);
		Serial.println("Starte Hardware-Initialisierung (AXP2101 + PCA9557 + SD_MMC)...");

		if (!initPowerAndExpander()) {
			Serial.println("[Fehler] AXP2101 oder PCA9557 nicht erreichbar!");
			return false;
		}
		Serial.println("[Info] AXP2101 & PCA9557 erfolgreich initialisiert.");

		SD_MMC.setPins(2, 1, 3);
		if (!SD_MMC.begin("/sdcard", true)) {
			Serial.println("Fehler: SD_MMC konnte nicht initialisiert werden!");
			return false;
		}

		Serial.println("SD-Karte erfolgreich über SD_MMC initialisiert!");
		return true;
	}

	void runFileTest() {
		Serial.println("\n--- Starte RAW-Dateien-Test ---");

		for (int i = 1; i <= 400; i++) {
			char filename[32];
			sprintf(filename, "/%d.raw", i);

			if (!SD_MMC.exists(filename)) {
				break; // Automatisch stoppen, wenn keine weitere Datei da ist
			}

			File file = SD_MMC.open(filename, FILE_READ);
			if (!file) {
				Serial.print("FEHLER beim Öffnen: ");
				Serial.println(filename);
				continue;
			}

			Serial.print("Gefunden -> ");
			Serial.print(filename);
			Serial.print(" | Größe: ");
			Serial.print(file.size());
			Serial.println(" Bytes");
			
			file.close();
		}

		Serial.println("--- Test beendet ---\n");
	}
};
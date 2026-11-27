# ESP32-S3-OMGIVNINGSRADAR
VAD SOM FINNS I LUFTEN HEMMA

## Projektets delar

- [Arduino-skissen för ESP32-S3](firmware/Omgivningsradar/Omgivningsradar.ino) innehåller radiomottagningen och den ursprungliga webbservern. Kopiera `secrets.example.h` till `secrets.h` bredvid skissen och välj ett eget lösenord för accesspunkten.
- [Mobilvyn](firmware/Omgivningsradar/data/index.html) kan öppnas lokalt. Välj **Visa exempel**, tryck på en adress och förhandsgranska ett kvitto.
- [Firmwareintegration](docs/mobilvy.md) beskriver LittleFS och loggformatet för verkliga observationer. Skissen använder ännu sin ursprungliga startsida. Händelselogg och mobilvy behöver kopplas in innan telefonen kan läsa historik från chippet.

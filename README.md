# ESP32-S3-OMGIVNINGSRADAR
VAD SOM FINNS I LUFTEN HEMMA

## Projektets delar

- [Arduino-skissen för ESP32-S3](firmware/Omgivningsradar/Omgivningsradar.ino) innehåller radiomottagningen och den ursprungliga webbservern. Kopiera `secrets.example.h` till `secrets.h` bredvid skissen och välj ett eget lösenord för accesspunkten.
- [Mobilvyn](firmware/Omgivningsradar/data/index.html) kan öppnas lokalt. Välj **Visa exempel**, tryck på en adress och förhandsgranska ett kvitto.
- [Firmwareintegration](docs/mobilvy.md) beskriver LittleFS och loggformatet för verkliga observationer. Mobilvyn ligger på `/` och den äldre översikten på `/legacy`. Vid första öppningen synkas loggens tid från telefonen.

## Börja här

Prova utan kort: packa upp arkivet, öppna firmware/Omgivningsradar/data/index.html och välj Livespår → Demo. På kortets nät väljer fliken ESP32 live. Den visar mottagen signalstyrka över tid med separata spår för observerade adresser. Översikten prioriterar kandidatspår och visar upp till sex. Välj en adress för en enskild kurva. Pauser längre än tio sekunder bryter linjen.

Klassningen i denna version använder två enkla BLE-ledtrådar: Remote ID-tjänsten FFFA med applikationskod 0D och minst 27 byte, respektive annonserat namn AXJANUSBWCDEVICE. Etiketterna är kandidater och kan missas eller imiteras. Grafen visar samtidiga observationer hos samma mottagare. Geografiska banor och fysisk kontakt mellan sändare kräver annan information.

Bygg i Arduino IDE med Espressifs ESP32-kärna, NimBLE-Arduino 1.4.3 och ArduinoJson 6. Välj exakt kortmodell och en partition med plats för LittleFS. Kopiera secrets.example.h till secrets.h och sätt lösenordet. Öppna Omgivningsradar.ino och bygg för kortet. Överför skissen och LittleFS-avbilden från data/ med ett uppladdningsverktyg för din IDE-version. Spara befintliga loggar före filsystemsbyte. Anslut sedan telefonen till Omgivningsradar och öppna http://192.168.4.1/.

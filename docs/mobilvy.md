# Radiologg på telefonen

Firmware använder den äldre NimBLE-Arduino 1.4.3-API:n. Välj kort och partition efter faktisk hårdvara. Lägg index.html i LittleFS via skissens data-katalog. En ny filsystemsavbild kan ersätta tidigare loggar. Kopiera först ut /api/observations från ett befintligt system.

Öppna kortets accesspunkt och http://192.168.4.1/. Lägg sidan på telefonens startskärm. Vid första öppningen efter omstart förankras chipets monotona tid i telefonens Unix-tid. Telefonens klocka måste därför gå rätt. Före synk ryms 96 händelser i kön. Överskott räknas som tappat. Loggen bevaras i LittleFS och varje rad har ett sessions-ID. Tappade händelser räknas sedan start. Fullt flashutrymme eller filgränsen 512 KiB stoppar nya skrivningar. Befintliga observationer går att läsa. Vid bortfall av ström kan de senaste raderna saknas.

Tryck Uppdatera för ett nytt urval. Välj tid och händelsetyp och öppna en adress för exakta tider och kvitto. För ett godkänt associationssvar avser adressen klienten, medan RSSI gäller det svar som accesspunkten sände. Wi-Fi-trafik visar sändarens adress. Under telefonanslutning pausas kanalhoppningen. Den tidigare översikten finns på /legacy och /api/networks.

Kontroll på kortet: synka via telefonen, starta en egen känd BLE-enhet, uppdatera och kontrollera adress och klockslag. Starta om och verifiera att tidigare rader finns kvar och nya rader får ett nytt sessions-ID.

# Radiologg på ESP32
Lägg data/index.html i projektets LittleFS-avbild och lägg till routingen nedan före server.begin(). Använd projektets befintliga WebServer och monterade LittleFS. Ingen formatering behövs. Om filsystemet innehåller befintliga loggar måste de bevaras vid överföringen.
```cpp
server.on("/", HTTP_GET, [] {
  File f = LittleFS.open("/index.html", "r");
  if (!f) { server.send(404); return; }
  server.streamFile(f, "text/html; charset=utf-8");
});
server.on("/api/observations", HTTP_GET, [] {
  File f = LittleFS.open("/observations.jsonl", "r");
  if (!f) { server.send(404); return; }
  server.streamFile(f, "application/x-ndjson");
});
```
Vyn läser en JSON-rad per mottagen händelse. Exempel
```json
{"mac":"02:00:00:00:00:A1","t":1795813200000,"type":"probe","rssi":-51}
```
t är Unix-tid i millisekunder från synkroniserad klocka. Lagra avsändaradressen med radiotypens faktiska betydelse. För assoc_ok gäller klientadressen i mottagarfältet på ett godkänt associationssvar. Typer: ble, probe, beacon, assoc_req, assoc_ok, data. Vyn grupperar på observerad adress och visar lokal tid på telefonen. Olika adresser kan tillhöra samma pryl. Samma adress behöver inte tillhöra samma pryl.
Den befintliga skissens /api/networks räcker endast till ögonblicksbilden. Integrationen behöver en händelselogg som fylls från mottagningen för att visa verkliga historiska tider. Skriv från en konsument utanför radiocallbacken. Använd en begränsad aktiv loggfil för denna version, som läser hela filen vid uppdatering.
Öppna kortets lokala adress i telefonens vanliga webbläsare och välj Lägg till på startskärmen. Genvägen kräver kontakt med samma chipadress. Öppna HTML-filen direkt och välj Visa exempel för att prova utan hårdvara. Utskrift använder systemets utskriftsdialog.

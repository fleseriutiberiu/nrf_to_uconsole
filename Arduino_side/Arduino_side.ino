// RF24 v1.6.x (TMRh20 / nRF24) – uConsole serial bridge, extended
#include <SPI.h>
#include <RF24.h>
#include <printf.h>

#define IS(s) (!strcmp_P(op, PSTR(s)))   // keeps command names in flash, saves RAM

RF24 radio(9, 10);              // CE, CSN

char    line[100];
uint8_t len = 0;
uint8_t txAddr[5] = { 0xE7, 0xE7, 0xE7, 0xE7, 0xE7 };
bool    listening   = false;
bool    dynamic     = false;
bool    ackPayloads = false;

uint8_t hexToBytes(const char* s, uint8_t* out, uint8_t max) {
  uint8_t n = 0;
  while (s[0] && s[1] && n < max) {
    char b[3] = { s[0], s[1], 0 };
    out[n++] = strtoul(b, NULL, 16);
    s += 2;
  }
  return n;
}

void printHex(const uint8_t* d, uint8_t n) {     // no newline
  for (uint8_t i = 0; i < n; i++) { if (d[i] < 16) Serial.print('0'); Serial.print(d[i], HEX); }
}

void reply(const __FlashStringHelper* k, long v) { Serial.print(k); Serial.print(' '); Serial.println(v); }
void ok()  { Serial.println(F("OK")); }
void err() { Serial.println(F("ERR")); }

void setListening(bool on) {
  if (on) radio.startListening();
  else    radio.stopListening(txAddr);
  listening = on;
}

bool readPayload(uint8_t* buf, uint8_t* n) {
  *n = dynamic ? radio.getDynamicPayloadSize() : radio.getPayloadSize();
  if (*n == 0 || *n > 32) { radio.flush_rx(); return false; }
  radio.read(buf, *n);
  return true;
}

void sendCmd(const char* hex, bool noAck) {
  uint8_t buf[32];
  uint8_t n = hexToBytes(hex, buf, 32);
  bool wasListening = listening;
  if (wasListening) setListening(false);

  if (radio.write(buf, n, noAck)) {
    Serial.print(F("OK"));
    uint8_t ack[32], an;
    if (ackPayloads && radio.available() && readPayload(ack, &an)) {
      Serial.print(' ');
      printHex(ack, an);
    }
    Serial.println();
  } else {
    Serial.println(F("FAIL"));
  }

  if (wasListening) setListening(true);
}

void scan(uint8_t reps) {
  uint8_t counts[126] = { 0 };
  uint8_t oldCh = radio.getChannel();
  bool wasListening = listening;

  for (uint8_t r = 0; r < reps; r++) {
    for (uint8_t ch = 0; ch < 126; ch++) {
      radio.setChannel(ch);
      radio.startListening();
      delayMicroseconds(170);
      radio.stopListening();
      if (radio.testRPD() && counts[ch] < 255) counts[ch]++;
    }
  }

  radio.setChannel(oldCh);
  setListening(wasListening);                    // restores RX mode or the TX address

  Serial.print(F("SCAN"));
  for (uint8_t ch = 0; ch < 126; ch++) { Serial.print(' '); Serial.print(counts[ch]); }
  Serial.println();
}

void handle(char* s) {
  char* op = strtok(s, " ");
  char* a  = strtok(NULL, " ");
  char* b  = strtok(NULL, " ");
  char* c  = strtok(NULL, " ");
  if (!op) return;

  // ---- basic settings ----
  if (IS("CH")) {
    if (a) radio.setChannel(atoi(a));
    reply(F("CH"), radio.getChannel());
  }
  else if (IS("PA")) {
    if (a) radio.setPALevel(atoi(a), b ? atoi(b) : 1);
    reply(F("PA"), radio.getPALevel());
  }
  else if (IS("RATE")) {
    if (a && !radio.setDataRate((rf24_datarate_e)atoi(a))) { err(); return; }
    reply(F("RATE"), radio.getDataRate());
  }
  else if (IS("RAD") && a && b) {
    radio.setRadiation(atoi(a), (rf24_datarate_e)atoi(b), c ? atoi(c) : 1);
    ok();
  }
  else if (IS("CRC")) {
    if (a) { int v = atoi(a); if (v) radio.setCRCLength((rf24_crclength_e)v); else radio.disableCRC(); }
    reply(F("CRC"), radio.getCRCLength());
  }
  else if (IS("RETRY") && a && b) { radio.setRetries(atoi(a), atoi(b)); ok(); }
  else if (IS("ACK") && a) {
    if (b) radio.setAutoAck(atoi(a), atoi(b));
    else   radio.setAutoAck(atoi(a));
    ok();
  }
  else if (IS("DYN") && a) {
    dynamic = atoi(a);
    if (dynamic) radio.enableDynamicPayloads(); else radio.disableDynamicPayloads();
    ok();
  }
  else if (IS("SIZE")) {
    if (a) radio.setPayloadSize(atoi(a));
    reply(F("SIZE"), radio.getPayloadSize());
  }
  else if (IS("AW") && a) { radio.setAddressWidth(atoi(a)); ok(); }

  // ---- addresses / pipes ----
  else if (IS("TXADDR") && a) {
    hexToBytes(a, txAddr, 5);
    if (!listening) radio.stopListening(txAddr);
    ok();
  }
  else if (IS("RXADDR") && a && b) {
    uint8_t ad[5] = { 0 };
    hexToBytes(b, ad, 5);
    radio.openReadingPipe(atoi(a), ad);
    ok();
  }
  else if (IS("CLOSE") && a) { radio.closeReadingPipe(atoi(a)); ok(); }
  else if (IS("LISTEN") && a) { setListening(atoi(a)); ok(); }

  // ---- ack payloads / no-ack ----
  else if (IS("ACKPL") && a) {
    ackPayloads = atoi(a);
    if (ackPayloads) { radio.enableDynamicPayloads(); dynamic = true; radio.enableAckPayload(); }
    else             radio.disableAckPayload();
    ok();
  }
  else if (IS("WACK") && a && b) {
    uint8_t buf[32];
    uint8_t n = hexToBytes(b, buf, 32);
    Serial.println(radio.writeAckPayload(atoi(a), buf, n) ? F("OK") : F("FAIL"));
  }
  else if (IS("DYNACK")) { radio.enableDynamicAck(); ok(); }

  // ---- sending ----
  else if (IS("SEND") && a)   sendCmd(a, false);
  else if (IS("SENDNA") && a) sendCmd(a, true);
  else if (IS("ARC"))         reply(F("ARC"), radio.getARC());

  // ---- power / diagnostics ----
  else if (IS("POWER") && a) { if (atoi(a)) radio.powerUp(); else radio.powerDown(); ok(); }
  else if (IS("RPD"))        reply(F("RPD"), radio.testRPD());
  else if (IS("SCAN"))       scan(a ? atoi(a) : 1);
  else if (IS("CARRIER") && a) {
    if (b) { radio.startConstCarrier((rf24_pa_dbm_e)atoi(a), atoi(b)); listening = false; }
    else     radio.stopConstCarrier();
    ok();
  }
  else if (IS("STATUS")) {
    Serial.print(F("STATUS "));
    Serial.print(radio.isChipConnected()); Serial.print(' ');
    Serial.println(radio.isPVariant());
  }
  else if (IS("FLUSH") && a) {
    if (a[0] == 'T') radio.flush_tx(); else radio.flush_rx();
    ok();
  }
  else if (IS("FIFO")) {
    Serial.print(F("FIFO "));
    Serial.print(radio.isFifo(true));  Serial.print(' ');
    Serial.print(radio.isFifo(false)); Serial.print(' ');
    Serial.println(radio.rxFifoFull());
  }
  else if (IS("DUMP")) radio.printPrettyDetails();
  else err();
}

void setup() {
  Serial.begin(115200);
  printf_begin();
  if (!radio.begin()) { Serial.println(F("ERR radio not found")); return; }
  radio.stopListening(txAddr);
  Serial.println(F("READY"));
}

void loop() {
  while (Serial.available()) {
    char ch = Serial.read();
    if (ch == '\n' || ch == '\r') { if (len) { line[len] = 0; handle(line); len = 0; } }
    else if (len < sizeof(line) - 1) line[len++] = ch;
  }

  uint8_t pipe, buf[32], n;
  if (listening && radio.available(&pipe) && readPayload(buf, &n)) {
    Serial.print(F("RX ")); Serial.print(pipe); Serial.print(' ');
    printHex(buf, n);
    Serial.println();
  }
}

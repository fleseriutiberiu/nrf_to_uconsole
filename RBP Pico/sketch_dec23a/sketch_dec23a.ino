#include <SPI.h>
#include <RF24.h>

// Wiring:

//  nRF pin | Signal | Pico GPIO | Pico phys pin | Set in code
//  --------+--------+-----------+---------------+----------------------
//     1    | GND    |    --     | 38 (any GND)  |  --
//     2    | VCC    |    --     | 36 (3V3 OUT)  |  -- (3.3 V ONLY!)
//     3    | CE     |   GP6     |      9        |  RF24 radio(6, 1, ...)
//     4    | CSN    |   GP1     |      2        |  RF24 radio(6, 1, ...)
//     5    | SCK    |   GP2     |      4        |  SPI.setSCK(2)
//     6    | MOSI   |   GP3     |      5        |  SPI.setTX(3)
//     7    | MISO   |   GP0     |      1        |  SPI.setRX(0)


uint8_t i;

// defining CE pin number,  CSN pin number on Arduino, and SPI speed to 16Mbps
RF24 radio(6, 1, 10000000);  

void setup(void) {
  Serial.begin(115200);
  Serial.println(F("Serial port initialized!!"));
  
 // here you set your Arduino board SPI pins
 // For Raspberry RP2040-ONE pin #0 is MISO, pin #1 is CSN, pin #2 is SCK, pin #3 is MOSI, pin #29 is CE of NRF24L01 
  SPI.setRX(0);
  SPI.setCS(1);
  SPI.setSCK(2);
  SPI.setTX(3);

  delay(1000);  
  Serial.println(F("SPI pins set!!"));
  
  SPI.begin();
  Serial.println(F("SPI initialized!!"));
  
  delay(1000);  
  RF();
  Serial.println(F("NRF initialized!!"));
}

void RF() {
  if (!radio.begin(&SPI)) {
    Serial.println(F("radio hardware not responding!!"));
    while (1) {} // hold program in infinite loop to prevent subsequent errors
  }

    delay(200);
    radio.setAutoAck(false);
    radio.stopListening();
    radio.setRetries(0, 0);
    radio.setPayloadSize(5);   ////SET VALUE ON RF24.CPP
    radio.setAddressWidth(3);  ////SET VALUE ON RF24.CPP
    radio.setPALevel(RF24_PA_MAX, true);
    radio.setDataRate(RF24_2MBPS);
    radio.setCRCLength(RF24_CRC_DISABLED);   
    radio.startConstCarrier(RF24_PA_MAX, 45);                                                
    radio.printPrettyDetails(); 
}

void loop(void) 
 { // JUST SWEEP THROUGH ALL 40 BLE CHANNELS
  for (i = 1; i < 80; i = i + 2) {  radio.setChannel(i); };
  }

  

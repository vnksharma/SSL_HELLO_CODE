/**
 * ESP32-C3 MQTTS EC200U Example (SPIFFS Version - FINAL WORKING)
 *
 * This version uses the correct SSL context (2), seclevel=1, and ISRG Root X1.
 *
 * *** FINAL FIX APPLIED ***
 * - SSL Context ID = 2 (consistent everywhere)
 * - seclevel = 1 (server auth only)
 * - Correct CA: isrgrootx.pem 
 * - Force-delete old certs
 * - Config SSL/MQTT BEFORE network activation
 */

#include <Arduino.h>
#include <HardwareSerial.h>
#include <string.h>
#include "SPIFFS.h"

// --- User Configuration ---
#define MODEM_RX 18
#define MODEM_TX 19
#define MODEM_BAUD 115200
#define MStat 2 // Status LED

// APN Configuration
#define APN "www"

// MQTT Broker Details
#define MQTT_SERVER "mqtts.lets.balwaan.com"
#define MQTT_PORT 8883
#define MQTT_USERNAME "lets-balwaan-mqtts"
#define MQTT_PASSWORD "Balwaanletsmqtts"
#define MQTT_CLIENT_ID "esp32-c3-device-01" // MUST be unique
#define MQTT_TOPIC "balwaan/test"

// Certificate file paths (USE isrgrootx1.pem)
#define CERT_FILENAME_ON_SPIFFS "/isrgrootx.pem"
#define CERT_FILENAME_ON_MODEM "isrgrootx.pem"
#define CERT_FULLPATH_ON_MODEM "UFS:isrgrootx.pem"
#define SSL_CONTEXT_ID 2  // *** MUST BE 2 ***

HardwareSerial modem(1);
bool mqttConnected = false;

// --- Utility Functions ---
String sendATCommand(String command, int timeout, String expectedResponse) {
  while (modem.available()) modem.read();
  
  if (command != "") {
    modem.println(command);
  }
  
  String response = "";
  long startTime = millis();
  
  Serial.print(">>> ");
  Serial.println(command);
  Serial.print("<<< ");

  while (millis() - startTime < timeout) {
    if (modem.available()) {
      char c = (char)modem.read();
      response += c;
      Serial.print(c);  
      
      if (expectedResponse != "" && response.indexOf(expectedResponse) != -1) {
        return response;
      }
      if (response.indexOf("ERROR") != -1) {
        return response;
      }
    }
  }
  Serial.println();
  if (expectedResponse == "" && response.indexOf("ERROR") == -1) return "OK"; 
  return response;
}

bool waitForActivation(uint32_t timeout = 30000) {
  Serial.println("\n[INFO] Waiting for PDP Context Activation...");
  long startTime = millis();
  while (millis() - startTime < timeout) {
    String response = sendATCommand("AT+QIACT?", 2000, "+QIACT: 1,1,1");
    if (response.indexOf("+QIACT: 1,1,1") != -1) {
      Serial.println("[INFO] PDP Context is active.");
      return true;
    }
    Serial.println("[INFO] Waiting... (PDP not active yet)");
    delay(2000);
  }
  Serial.println("[ERROR] PDP activation timed out!");
  return false;
}

bool checkFileOnModem(const char* filename) {
  Serial.println("\n[INFO] Checking for file on modem...");
  String response = sendATCommand("AT+QFLST", 5000, "OK");
  if (response.indexOf(filename) != -1) {
    Serial.println("[INFO] File found on modem.");
    return true;
  }
  Serial.println("[INFO] File not found on modem.");
  return false;
}

bool uploadFileToModem(const char* spiffsFilename, const char* modemFilename) {
  Serial.println("\n[INFO] Uploading file from SPIFFS to modem...");
  
  File file = SPIFFS.open(spiffsFilename, "r");
  if (!file) {
    Serial.print("[ERROR] Failed to open file: ");
    Serial.println(spiffsFilename);
    return false;
  }
  size_t fileSize = file.size();
  Serial.print("[INFO] File size: ");
  Serial.println(fileSize);

  String cmd = "AT+QFUPL=\"" + String(modemFilename) + "\"," + String(fileSize) + ",100";
  
  if (sendATCommand(cmd, 5000, "CONNECT").indexOf("CONNECT") == -1) {
    Serial.println("!! No CONNECT received.");
    file.close();
    return false;
  }

  Serial.println("[INFO] Sending file data...");
  uint8_t buffer[256];
  size_t bytesSent = 0;
  while (bytesSent < fileSize) {
    size_t bytesToRead = file.read(buffer, sizeof(buffer));
    if (bytesToRead == 0) break;
    modem.write(buffer, bytesToRead);
    bytesSent += bytesToRead;
    Serial.print(".");
  }
  Serial.println("\n[INFO] File data sent.");
  file.close();

  if (sendATCommand("", 10000, "OK").indexOf("OK") != -1) {
    Serial.println(">> Cert Uploaded: " + String(modemFilename));
    delay(1000);
    return true;
  } else {
    Serial.println("!! Upload failed: No OK.");
    return false;
  }
}

// --- Connection Functions ---
bool initAndCheckNetwork() {
  if (sendATCommand("AT", 2000, "OK").indexOf("OK") == -1) {
    Serial.println("\n[ERROR] Modem not ready.");
    return false;
  }
  Serial.println("\n[INFO] Modem: OK.");
  
  sendATCommand("ATE0", 500, "OK");
  sendATCommand("AT+CFUN=1", 10000, "OK");

  if (sendATCommand("AT+CPIN?", 5000, "+CPIN: READY").indexOf("READY") == -1) return false;
  if (sendATCommand("AT+CSQ", 1000, "+CSQ:").indexOf("+CSQ:") == -1) return false;
  String reg = sendATCommand("AT+CREG?", 2000, "OK");
  if (reg.indexOf("+CREG: 0,1") == -1 && reg.indexOf("+CREG: 0,5") == -1) return false;
  if (sendATCommand("AT+CGATT=1", 1000, "OK").indexOf("OK") == -1) return false;
  Serial.println("\n[INFO] SIM/Network OK.");
  return true;
}

bool configureSSL() {
  Serial.println("\n[INFO] Deleting old certs...");
  sendATCommand("AT+QFDEL=\"" + String(CERT_FULLPATH_ON_MODEM) + "\"", 5000, "");
  sendATCommand("AT+QFDEL=\"UFS:ca.crt\"", 5000, "");
  sendATCommand("AT+QFDEL=\"UFS:client.crt\"", 5000, "");
  sendATCommand("AT+QFDEL=\"UFS:client.key\"", 5000, "");
  sendATCommand("AT+QFDEL=\"UFS:isrgroot.pem\"", 5000, "");
  sendATCommand("AT+QFDEL=\"UFS:isrgrootx1.pem\"", 5000, "");
  Serial.println("[INFO] Cleanup done.");

  if (!checkFileOnModem(CERT_FILENAME_ON_MODEM)) {
    if (!uploadFileToModem(CERT_FILENAME_ON_SPIFFS, CERT_FILENAME_ON_MODEM)) {
      Serial.println("[ERROR] Failed to upload cert!");
      return false;
    }
  } else {
    Serial.println("[INFO] Cert already on modem.");
  }

  Serial.println("\n[INFO] Configuring SSL Context (ID=2)...");
  if (sendATCommand("AT+QSSLCFG=\"sslversion\"," + String(SSL_CONTEXT_ID) + ",4", 1000, "OK").indexOf("OK") == -1) return false;
  if (sendATCommand("AT+QSSLCFG=\"ciphersuite\"," + String(SSL_CONTEXT_ID) + ",0XFFFF", 1000, "OK").indexOf("OK") == -1) return false;
  if (sendATCommand("AT+QSSLCFG=\"seclevel\"," + String(SSL_CONTEXT_ID) + ",1", 1000, "OK").indexOf("OK") == -1) return false;  // SERVER AUTH ONLY
  if (sendATCommand("AT+QSSLCFG=\"cacert\"," + String(SSL_CONTEXT_ID) + ",\"" + String(CERT_FULLPATH_ON_MODEM) + "\"", 1000, "OK").indexOf("OK") == -1) return false;
  if (sendATCommand("AT+QSSLCFG=\"ignorelocaltime\"," + String(SSL_CONTEXT_ID) + ",1", 1000, "OK").indexOf("OK") == -1) return false;
  if (sendATCommand("AT+QSSLCFG=\"sni\"," + String(SSL_CONTEXT_ID) + ",1", 1000, "OK").indexOf("OK") == -1) return false;
  
  Serial.println("[INFO] SSL Configured.");
  return true;
}

bool configureMQTT() {
  Serial.println("\n[INFO] Configuring MQTT...");
  if (sendATCommand("AT+QMTCFG=\"pdpcid\",0,1", 1000, "OK").indexOf("OK") == -1) return false;
  if (sendATCommand("AT+QMTCFG=\"ssl\",0,1," + String(SSL_CONTEXT_ID), 1000, "OK").indexOf("OK") == -1) return false;  // SSL CONTEXT = 2
  if (sendATCommand("AT+QMTCFG=\"version\",0,4", 1000, "OK").indexOf("OK") == -1) return false;
  Serial.println("[INFO] MQTT Configured.");
  return true;
}

bool activateNetwork() {
  sendATCommand("AT+QIDEACT=1", 5000, "");
  String apnCmd = "AT+QICSGP=1,1,\"" + String(APN) + "\",\"\",\"\",0";
  if (sendATCommand(apnCmd, 5000, "OK").indexOf("OK") == -1) return false;
  if (sendATCommand("AT+QIACT=1", 30000, "OK").indexOf("OK") == -1) return false;
  return waitForActivation();
}

bool connectModemAndMQTT() {
  if (!initAndCheckNetwork()) return false;
  if (!configureSSL()) return false;
  if (!configureMQTT()) return false;
  if (!activateNetwork()) return false;

  Serial.print("[INFO] Opening MQTT connection...");
  String openCmd = "AT+QMTOPEN=0,\"" + String(MQTT_SERVER) + "\"," + String(MQTT_PORT);
  if (sendATCommand(openCmd, 15000, "+QMTOPEN: 0,0").indexOf("+QMTOPEN: 0,0") == -1) {
    Serial.println("\n[ERROR] QMTOPEN failed.");
    return false;
  }
  Serial.println("\n[INFO] MQTT Network Open.");

  String connCmd = "AT+QMTCONN=0,\"" + String(MQTT_CLIENT_ID) + "\",\"" + String(MQTT_USERNAME) + "\",\"" + String(MQTT_PASSWORD) + "\"";
  if (sendATCommand(connCmd, 15000, "+QMTCONN: 0,0,0").indexOf("+QMTCONN: 0,0,0") == -1) {
    Serial.println("\n[ERROR] QMTCONN failed.");
    sendATCommand("AT+QMTCLOSE=0", 2000, "OK");
    return false;
  }
  Serial.println("\n[INFO] MQTT Connected!");
  return true;
}

bool mqttPublish(const char* payload) {
  static int msgId = 1;
  String pubCmd = "AT+QMTPUB=0," + String(msgId++) + ",0,0,\"" + String(MQTT_TOPIC) + "\"";
  
  if (sendATCommand(pubCmd, 3000, ">").indexOf(">") == -1) return false;
  
  modem.print(payload);
  modem.write(0x1A);
  
  String exp = "+QMTPUB: 0," + String(msgId - 1) + ",0";
  if (sendATCommand("", 5000, exp).indexOf(exp) != -1) {
    Serial.println("\n[INFO] Published!");
    digitalWrite(MStat, HIGH); delay(100); digitalWrite(MStat, LOW);
    return true;
  }
  return false;
}

// --- Setup & Loop ---
void setup() {
  Serial.begin(115200);
  pinMode(MStat, OUTPUT);
  modem.begin(MODEM_BAUD, SERIAL_8N1, MODEM_RX, MODEM_TX);

  Serial.println("--- EC200U MQTTS (FINAL WORKING) ---");
  
  if (!SPIFFS.begin(true)) {
    Serial.println("[ERROR] SPIFFS Failed!");
    while(1) delay(1000);
  }
  Serial.println("[INFO] SPIFFS OK.");

  mqttConnected = connectModemAndMQTT();
  if (!mqttConnected) Serial.println("\n[FATAL] Initial connect failed.");
}

void loop() {
  static unsigned long last = 0;
  const long interval = 10000;

  while (modem.available()) Serial.print((char)modem.read());

  if (!mqttConnected) {
    Serial.println("\n[WARN] Reconnecting...");
    delay(2000);
    mqttConnected = connectModemAndMQTT();
  }

  if (mqttConnected && millis() - last >= interval) {
    last = millis();
    if (!mqttPublish("hello")) mqttConnected = false;
  }
}
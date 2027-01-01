#pragma once
// Remplace lib/MqttLink/MqttConfig.h dans le banc, qui le donne à g++ par -include
#define MQTT_HOST "broker-simule"
#define MQTT_PORT 8883
#define MQTT_USER "alarme"
#define MQTT_PASSWORD "banc"
#define MQTT_ORDER_KEY "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"
#define MQTT_BROKER_CERT "certificat"

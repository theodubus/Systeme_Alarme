#ifndef MQTTLINK_H
#define MQTTLINK_H

// Le réseau de la liaison avec le serveur (ADR-0008) : le client MQTT d'ESP-IDF, en TLS, et la tâche `liaison`, la seule à
// attendre qu'il réponde. Ce qui se publie et ce qu'un ordre fait se décide dans lib/ServerLink.

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "Alarm.h"
#include "EventQueue.h"

// Faux sans MqttConfig.h, ou s'il ne donne pas d'adresse : rien ne démarre, aucun événement n'a à attendre
bool mqttLinkConfigured();

// À appeler une fois, dans setup(). La tâche attend elle-même le WiFi. nullptr : liaison pas réglée
TaskHandle_t startMqttLink(Alarm& alarm, EventQueue& events);

#endif

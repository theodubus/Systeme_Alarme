#ifndef HTTPSERVER_H
#define HTTPSERVER_H

#include <Arduino.h>
#include "Alarm.h"

// Le serveur ne lit et ne change l'alarme que par ce module : état, compte à rebours, délais,
// armer, désarmer (ADR-0001). undatedEvents : les événements sans date, en JSON, que /history ajoute au journal (ADR-0006)
void setupServer(Alarm& alarm, String (*undatedEvents)());
void handleServerRequests();

#endif

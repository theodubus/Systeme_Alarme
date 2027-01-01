#ifndef DETECTIONHISTORY_H
#define DETECTIONHISTORY_H

#include <Arduino.h>
#include "TimeManager.h"

#define MAX_HISTORY 50

struct DetectionEvent {
  String timestamp;
  String event;  // "MOTION_START" ou "MOTION_STOP"
  time_t rawTime = 0;
};

class DetectionHistory {
  private:
    DetectionEvent history[MAX_HISTORY];
    int historyCount = 0;
    
  public:
    // Ajouter un événement, daté de l'instant où il est arrivé
    void addEvent(const String& event, time_t at);
    
    // Les événements en JSON, séparés par des virgules, sans les crochets du tableau
    String getHistoryJSON();
    
    // Récupérer un événement par index
    DetectionEvent getEvent(int index);

    // Nombre d'événements
    int getCount();
};

extern DetectionHistory motionHistory;

#endif

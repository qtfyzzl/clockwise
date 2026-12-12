#pragma once

#include <Arduino.h>

#include "gfx/Super_Mario_Bros__24pt7b.h"

#include <Adafruit_GFX.h>
#include <Tile.h>
#include <Locator.h>
#include <Game.h>
#include <Object.h>
#include <ImageUtils.h>
// Commons
#include <IClockface.h>
#include <CWDateTime.h>

#include "gfx/assets.h"
#include "gfx/mario.h"
#include "gfx/block.h"

class MarioClockface: public IClockface {
  private:
    Adafruit_GFX* _display;
    CWDateTime* _dateTime = nullptr;
    EventBus _eventBus;
    Tile _ground;
    Object _bush;
    Object _cloud1;
    Object _cloud2;
    Object _hill;
    Mario _mario;
    Block _hourBlock;
    Block _minuteBlock;
    unsigned long _lastMillis = 0;
    void updateTime();

  public:
    MarioClockface(Adafruit_GFX* display);
    void setup(CWDateTime *dateTime);
    void update();
    void externalEvent(int type);

};

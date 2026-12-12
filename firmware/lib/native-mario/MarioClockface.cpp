
#include "MarioClockface.h"

const char* FORMAT_TWO_DIGITS = "%02d";

MarioClockface::MarioClockface(Adafruit_GFX* display)
  : _display(display),
    _ground(GROUND, 8, 8),
    _bush(BUSH, 21, 9),
    _cloud1(CLOUD1, 13, 12),
    _cloud2(CLOUD2, 13, 12),
    _hill(HILL, 20, 22),
    _mario(23, 40),
    _hourBlock(13, 8),
    _minuteBlock(32, 8)
{
  Locator::provide(display);
  Locator::provide(&_eventBus);
}

void MarioClockface::setup(CWDateTime *dateTime) {
  _dateTime = dateTime;
  _lastMillis = 0;
  _eventBus.clear();

  Locator::getDisplay()->setFont(&Super_Mario_Bros__24pt7b);
  Locator::getDisplay()->fillRect(0, 0, 64, 64, SKY_COLOR);

  _ground.fillRow(DISPLAY_HEIGHT - _ground._height);

  _bush.draw(43, 47);
  _hill.draw(0, 34);
  _cloud1.draw(0, 21);
  _cloud2.draw(51, 7);

  updateTime();

  _hourBlock.init();
  _minuteBlock.init();
  _mario.init();
}

void MarioClockface::update() {
  _hourBlock.update();
  _minuteBlock.update();
  _mario.update();

  if (_dateTime->getSecond() == 0 && millis() - _lastMillis > 1000) {
    _mario.jump();
    updateTime();
    _lastMillis = millis();
  }
}

void MarioClockface::updateTime() {
  _hourBlock.setText(String(_dateTime->getHour()));
  _minuteBlock.setText(String(_dateTime->getMinute(FORMAT_TWO_DIGITS)));
}

void MarioClockface::externalEvent(int type) {
  if (type == 0) {  //TODO create an enum
    _mario.jump();
    updateTime();
  }
}

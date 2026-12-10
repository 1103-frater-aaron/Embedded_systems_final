// Aaron Frater
#include <LiquidCrystal.h>
#include <RTClib.h>
#include <Wire.h>
#include <SparkFun_AS7343.h>
#include <avr/interrupt.h>

#define RDA 0x80
#define TBE 0x20

// USART0 registers.
volatile unsigned char *myUCSR0A = (unsigned char *)0x00C0;
volatile unsigned char *myUCSR0B = (unsigned char *)0x00C1;
volatile unsigned char *myUCSR0C = (unsigned char *)0x00C2;
volatile unsigned int  *myUBRR0  = (unsigned int *)0x00C4;
volatile unsigned char *myUDR0   = (unsigned char *)0x00C6;

// ADC registers.
volatile unsigned char *my_ADMUX = (unsigned char *)0x7C;
volatile unsigned char *my_ADCSRB = (unsigned char *)0x7B;
volatile unsigned char *my_ADCSRA = (unsigned char *)0x7A;
volatile unsigned int *my_ADC_DATA = (unsigned int *)0x78;

// ATmega2560 GPIO registers. These are data-memory addresses.
volatile uint8_t * const ddr_b  = (volatile uint8_t *)0x24;
volatile uint8_t * const port_b = (volatile uint8_t *)0x25;
volatile uint8_t * const pin_e  = (volatile uint8_t *)0x2C;
volatile uint8_t * const ddr_e  = (volatile uint8_t *)0x2D;
volatile uint8_t * const port_e = (volatile uint8_t *)0x2E;
volatile uint8_t * const pin_h  = (volatile uint8_t *)0x100;
volatile uint8_t * const ddr_h  = (volatile uint8_t *)0x101;
volatile uint8_t * const port_h = (volatile uint8_t *)0x102;
volatile uint8_t * const ddr_g  = (volatile uint8_t *)0x33;
volatile uint8_t * const port_g = (volatile uint8_t *)0x34;
// External interrupt registers
volatile uint8_t * const myEICRB = (volatile uint8_t *)0x6A;
volatile uint8_t * const myEIMSK = (volatile uint8_t *)0x3D;
volatile uint8_t * const myEIFR  = (volatile uint8_t *)0x3C;

RTC_DS1307 rtc;
SfeAS7343ArdI2C sensor;

const int RS = 22, EN = 23, D4 = 24, D5 = 25, D6 = 26, D7 = 27;
LiquidCrystal lcd(RS, EN, D4, D5, D6, D7);

// Arduino pin numbers used to select the status LED in showLED().
const int RedLED = 12, YellowLED = 11, GreenLED = 10, BlueLED = 9;

// Bit positions within the ATmega2560 ports.
const uint8_t RED_LED_MASK     = 1U << 6;  // D12 / PB6
const uint8_t YELLOW_LED_MASK  = 1U << 5;  // D11 / PB5
const uint8_t GREEN_LED_MASK   = 1U << 4;  // D10 / PB4
const uint8_t BLUE_LED_MASK    = 1U << 6;  // D9  / PH6
const uint8_t READING_LED_MASK = 1U << 5;  // D8  / PH5
const uint8_t ON_BUTTON_MASK = 1U << 5;  // D3 / PE5
const uint8_t OFF_BUTTON_MASK  = 1U << 3;  // D6  / PH3
const uint8_t RESET_BTN_MASK   = 1U << 3;  // D5  / PE3
const uint8_t RELAY_MASK       = 1U << 5; //  D4  / PG5 
const uint8_t STATUS_LED_MASK_B = RED_LED_MASK | YELLOW_LED_MASK | GREEN_LED_MASK;
const uint8_t LED_MASK_H = BLUE_LED_MASK | READING_LED_MASK;
const uint8_t BUTTON_MASK_H = OFF_BUTTON_MASK;
const uint8_t BUTTON_MASK_E = ON_BUTTON_MASK | RESET_BTN_MASK;

const int TankSetPin = 0;  // A0, the ADC channel for the volume potentiometer.
const int PumpRelay = 4;

const unsigned long ReadingInterval = 15UL * 60 * 1000;
const unsigned long four_hours = 4UL * 60 * 60 * 1000;
const unsigned long BOUNCE_WAIT_TIME = 500;

unsigned long currentTime = 0;
unsigned long lastReadingTime = 0;
unsigned long lastTimeOnTriggered = 0;
unsigned long lastTimeOffTriggered = 0;
unsigned long lastTimeResetTriggered = 0;
unsigned long pump_start = 0;
unsigned long four_hour_start = 0;
unsigned long pump_treat_time = 0;
int treatment_counter = 0;
int gallons = 0;
float old_ammonia_value = 0.00;
float new_ammonia_value = 0.00;
volatile bool on_pressed = false;

enum class Mode { OFF, CALIBRATE, IDLE, LIGHT_ON, READING, LIGHT_OFF, ACTIVE, ERROR };
Mode currentMode = Mode::OFF;
unsigned long modeLastChanged = 0;

// functions
void interrupt_init();
bool onPressed();
void setMode(Mode newMode);
void U0init(int U0baud);
void adc_init();
unsigned int adc_read(unsigned char adc_channel_num);
unsigned char U0kbhit();
unsigned char U0getchar();
void U0putchar(unsigned char U0pdata);
void U0printText(const char *text);
void U0printDecimal(double value);
bool initAmmoniaSensor();
void ammonia_read(float *old_ammonia_value, float *new_ammonia_value);
unsigned long pump_calculator(float ammonia, int volume);
void time_stamp();
void showLED(int selectedPin);

void initLedAndButtonPins();

ISR(INT5_vect) {
  on_pressed = true;
}

void setup() {
  initLedAndButtonPins();
  U0init(9600);
  rtc.begin();
  adc_init();
  interrupt_init(); 

  Wire.begin();
  if (!initAmmoniaSensor()) {
    U0printText("Ammonia sensor setup failed.");
    U0putchar('\n');
    setMode(Mode::ERROR);
    showLED(BlueLED);
    return;
  }
  lcd.begin(16, 2);
  setMode(Mode::OFF);
  showLED(RedLED);
}

void loop() {
  currentTime = millis();

  if (currentMode == Mode::OFF) {
    if (onPressed()) {
      setMode(Mode::CALIBRATE);
      showLED(YellowLED);
    }
  } else if (currentMode == Mode::CALIBRATE) {
    gallons = map(adc_read(TankSetPin), 0, 1023, 1, 100);
    lcd.setCursor(0, 1);
    lcd.print(gallons);
    if (onPressed()) {
      setMode(Mode::LIGHT_ON);
      U0printText("Gallons = ");
      U0printDecimal(gallons);
      U0putchar('\n');
      showLED(YellowLED);
    }
  } else if (currentMode == Mode::IDLE) {
    if (currentTime > modeLastChanged + (15UL * 1000 * 60)) {
      U0printText("changing cause of time\n");
      setMode(Mode::LIGHT_ON);
    } else if (onPressed()) {
      U0printText("changing cause of button\n");
      setMode(Mode::LIGHT_ON);
    }
  } else if (currentMode == Mode::ACTIVE) {
    *port_g |=  RELAY_MASK;  // Drive pin 4 HIGH.;
    lcd.setCursor(0, 1);
    lcd.print("NH4=");
    lcd.print(new_ammonia_value);
    if (currentTime > modeLastChanged + pump_treat_time) {
      setMode(Mode::IDLE);
      showLED(YellowLED);
      *port_g &=  ~RELAY_MASK;  // Drive pin 4 LOW;
    }
  } else if (currentMode == Mode::LIGHT_ON) {
    *port_h |= READING_LED_MASK;
    if (currentTime > modeLastChanged + 5000) {
      setMode(Mode::READING);
    }
  } else if (currentMode == Mode::READING) {
    ammonia_read(&old_ammonia_value, &new_ammonia_value);
    lcd.setCursor(0, 1);
    lcd.print("NH4 = ");
    lcd.print(new_ammonia_value, 2);
    setMode(Mode::LIGHT_OFF);
  } else if (currentMode == Mode::LIGHT_OFF) {
    if (currentTime > modeLastChanged + 5000) {
      *port_h &= ~READING_LED_MASK;

      if (new_ammonia_value > .02 && treatment_counter <4) {
        if(four_hour_start != 0 && currentTime >= four_hour_start + four_hours){
          treatment_counter =0;
        }
        treatment_counter += 1;
        pump_treat_time = pump_calculator(new_ammonia_value, gallons);
        U0printText("Treatment Time: ");
        U0printDecimal(pump_treat_time);
        U0printText("\nPump Running ");
        U0putchar('\n');
        lcd.setCursor(0, 1);
        lcd.print("PUMPING");
        setMode(Mode::ACTIVE);
        showLED(GreenLED);
        four_hour_start = millis();
      } else if (new_ammonia_value > .02 && treatment_counter >= 4){
          setMode(Mode::ERROR);
          showLED(BlueLED);
      } else {
          if(four_hour_start != 0 && currentTime >= four_hour_start + four_hours){
            treatment_counter =0;
          }
          setMode(Mode::IDLE);
          showLED(YellowLED); 
      }
      U0printText("Treatment Count: ");
      U0printDecimal(treatment_counter);
      U0putchar('\n');
    }
  } else if (currentMode == Mode::ERROR) {
    if (resetPressed()) {
      treatment_counter = 0;
      setMode(Mode::IDLE);
      showLED(YellowLED);
    }
  }

  if (offPressed()) {
    setMode(Mode::OFF);
    showLED(RedLED);
    *port_h &= ~READING_LED_MASK;
    *port_g &=  ~RELAY_MASK;  // Drive pin 4 LOW
  }
}

void initLedAndButtonPins() {
  // Set the output low before making the LED pins outputs 
  *port_b &= ~STATUS_LED_MASK_B;
  *ddr_b |= STATUS_LED_MASK_B;
  *port_h &= ~LED_MASK_H;
  *ddr_h |= LED_MASK_H;

  // DDR = 0 chooses input. PORT = 1 enables the internal pull up 
  *ddr_h &= ~BUTTON_MASK_H;
  *port_h |= BUTTON_MASK_H;
  *ddr_e &= ~BUTTON_MASK_E;
  *port_e |= BUTTON_MASK_E;
  // Configrue the pump relay
  *port_g &= ~RELAY_MASK;
  *ddr_g  |=  RELAY_MASK;
}

void interrupt_init() {
  cli();  // Disable interrupts

  // Temporarily disable INT5
  *myEIMSK &= ~(1U << 5);

  // Configure INT5 for falling edge
  *myEICRB |= (1U << 3);
  *myEICRB &= ~(1U << 2);

  // Clear any pending INT5 interrupt
  *myEIFR = (1U << 5);

  // Allow the first button press immediately
  lastTimeOnTriggered = millis() - BOUNCE_WAIT_TIME;

  // Enable INT5
  *myEIMSK |= (1U << 5);

  sei();  // Enable interrupts
}

void adc_init() {
  *my_ADCSRA |= 0b10000000;  // Enable ADC.
  *my_ADCSRA &= 0b11011111;  // Disable auto-trigger.
  *my_ADCSRA &= 0b11110111;  // Disable ADC interrupt.
  *my_ADCSRA &= 0b11111000;  // Clear prescaler select bits.

  *my_ADCSRB &= 0b11110111;  // Clear MUX5.
  *my_ADCSRB &= 0b11111000;  // Clear trigger source bits.

  *my_ADMUX &= 0b01111111;
  *my_ADMUX |= 0b01000000;  // Use AVCC as reference.
  *my_ADMUX &= 0b11011111;  // Right-adjust result.
  *my_ADMUX &= 0b11100000;  // Clear MUX[4:0].
}

void U0init(int U0baud) {
  unsigned long FCPU = 16000000;
  unsigned int tbaud = (FCPU / 16 / U0baud - 1);
  *myUCSR0A = 0x20;
  *myUCSR0B = 0x18;
  *myUCSR0C = 0x06;
  *myUBRR0 = tbaud;
}

unsigned char U0kbhit() {
  return *myUCSR0A & RDA;
}

unsigned char U0getchar() {
  return *myUDR0;
}

void U0putchar(unsigned char U0pdata) {
  while ((*myUCSR0A & TBE) == 0) {}
  *myUDR0 = U0pdata;
}

void U0printText(const char *text) {
  for (unsigned int i = 0; text[i] != '\0'; i++) {
    U0putchar(text[i]);
  }
}

void U0printDecimal(double value) {
  char text[48];
  dtostrf(value, 1, 2, text);
  U0printText(text);
}

bool onPressed() {
  bool buttonEvent;

  // Critical section
  uint8_t savedSREG = SREG;
  cli();

  buttonEvent = on_pressed;
  on_pressed = false;

  SREG = savedSREG;

  // Check interrupt flag and debounce
  if (buttonEvent && (millis() - lastTimeOnTriggered) >= BOUNCE_WAIT_TIME) {
    lastTimeOnTriggered = millis();
    U0printText("On pressed\n");
    return true;
  }
  return false;
}

bool offPressed() {
  if ((*pin_h & OFF_BUTTON_MASK) == 0 && (millis() - lastTimeOffTriggered) >= BOUNCE_WAIT_TIME) {
    lastTimeOffTriggered = millis();
    U0printText("Off pressed\n");
    return true;
  }
  return false;
}

bool resetPressed() {
  if ((*pin_e & RESET_BTN_MASK) == 0 && (millis() - lastTimeResetTriggered) >= BOUNCE_WAIT_TIME) {
    lastTimeResetTriggered = millis();
    U0printText("Reset pressed\n");
    return true;
  }
  return false;
}

void setMode(Mode newMode) {
  const char *label;
  switch (newMode) {
    case Mode::OFF:       label = "OFF";       break;
    case Mode::CALIBRATE: label = "CALIBRATE"; break;
    case Mode::IDLE:      label = "IDLE";      break;
    case Mode::LIGHT_ON:  label = "LIGHT ON";  break;
    case Mode::READING:   label = "Reading";   break;
    case Mode::LIGHT_OFF: label = "Light Off"; break;
    case Mode::ACTIVE:    label = "ACTIVE";    break;
    case Mode::ERROR:     label = "ERROR";     break;
    default:              label = "UNKNOWN";   break;
  }

  currentMode = newMode;
  modeLastChanged = millis();

  time_stamp();
  U0printText(" Mode= ");
  U0printText(label);
  U0putchar('\n');

  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(label);
}

bool initAmmoniaSensor() {
  return sensor.begin() &&
         sensor.powerOn() &&
         sensor.setAutoSmux(AUTOSMUX_18_CHANNELS) &&
         sensor.enableSpectralMeasurement() &&
         sensor.ledOff();
}

void ammonia_read(float *old_ammonia_value, float *new_ammonia_value) {
  bool success = sensor.readSpectraDataFromSensor();
  float blue;
  float green;
  if (success) {
    blue = sensor.getBlue();
    green = sensor.getGreen();
    U0printDecimal(green);
    U0putchar('\n');
    U0printDecimal(blue);
    U0putchar('\n');
  } else {
    setMode(Mode::ERROR);
    showLED(BlueLED);
    return;
  }

  *old_ammonia_value = *new_ammonia_value;
  if (green <= 0.0) {
    U0printText("Card match: Unclassified");
    U0putchar('\n');
    U0printText("Green = ");
    U0printDecimal(green);
    U0putchar('\n');
    *new_ammonia_value = 0.0;
  } else {
    float ratio = blue / green;
    U0printText("Blue / Green= ");
    U0printDecimal(ratio);
    U0putchar('\n');

    if (ratio <= 0.50) {
      U0printText("Card match: 0.02 ppm");
      U0putchar('\n');
      *new_ammonia_value = .02;
    } else if (ratio <= 0.74) {
      U0printText("Card match: 0.05 ppm");
      U0putchar('\n');
      *new_ammonia_value = .05;
    } else if (ratio <= 1.38) {
      U0printText("Card match: 0.20 ppm");
      U0putchar('\n');
      *new_ammonia_value = .2;
    } else if (ratio <= 9.20) {
      U0printText("Card match: 0.50 ppm");
      U0putchar('\n');
      *new_ammonia_value = .50;
    } else {
      U0printText("Card match: Unclassified");
      U0putchar('\n');
    }
  }
  U0printText("New ammonia = ");
  U0printDecimal(*new_ammonia_value);
  U0putchar('\n');
  U0printText("Old ammonia = ");
  U0printDecimal(*old_ammonia_value);
  U0putchar('\n');
}

unsigned long pump_calculator(float ammonia, int volume) {
  const float ammonia_neutralizer = .005;
  const float pump_rate = .05;
  const float ammonia_factor = ammonia / .01;
  const float dilution_factor = 1.0;

  float total_neutralizer = ammonia_neutralizer * ammonia_factor * volume;
  float diluted_total = dilution_factor * total_neutralizer;
  unsigned long pump_treat_time = (diluted_total / pump_rate) * 1000;
  return pump_treat_time;
}

unsigned int adc_read(unsigned char adc_channel_num) {
  *my_ADMUX &= 0b11100000;   // Clear MUX[4:0].
  *my_ADCSRB &= 0b11110111;  // Clear MUX5.
  *my_ADMUX |= adc_channel_num;

  *my_ADCSRA |= 0b01000000;  // Start conversion.
  while ((*my_ADCSRA & 0x40) != 0) {}
  return *my_ADC_DATA & 0x03FF;
}

void time_stamp() {
  DateTime now = rtc.now();
  String timestamp = now.timestamp(DateTime::TIMESTAMP_TIME);

  for (unsigned int i = 0; i < timestamp.length(); i++) {
    U0putchar(timestamp[i]);
  }
}

void showLED(int selectedPin) {
  *port_b &= ~STATUS_LED_MASK_B;
  *port_h &= ~BLUE_LED_MASK;

  switch (selectedPin) {
    case RedLED:    *port_b |= RED_LED_MASK;    break;
    case YellowLED: *port_b |= YELLOW_LED_MASK; break;
    case GreenLED:  *port_b |= GREEN_LED_MASK;  break;
    case BlueLED:   *port_h |= BLUE_LED_MASK;   break;
  }
}
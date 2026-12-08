//Aaron Frater
//libraries
#include <LiquidCrystal.h> // LCD library 
#include <RTClib.h> //clock library 
#include <Wire.h>
#include <SparkFun_AS7343.h>// light sensor library 

#define RDA 0x80
#define TBE 0x20  
//register addresses for the serial monitor 
volatile unsigned char *myUCSR0A = (unsigned char *)0x00C0;
volatile unsigned char *myUCSR0B = (unsigned char *)0x00C1;
volatile unsigned char *myUCSR0C = (unsigned char *)0x00C2;
volatile unsigned int  *myUBRR0  = (unsigned int *) 0x00C4;
volatile unsigned char *myUDR0   = (unsigned char *)0x00C6;
//register addresses for the Digital to analog 
volatile unsigned char* my_ADMUX = (unsigned char*) 0x7C;
volatile unsigned char* my_ADCSRB = (unsigned char*) 0x7B;
volatile unsigned char* my_ADCSRA = (unsigned char*) 0x7A;
volatile unsigned int* my_ADC_DATA = (unsigned int*) 0x78;

RTC_DS1307 rtc;// clock name 
SfeAS7343ArdI2C sensor; // sensor name 

// LCD pins 
const int RS = 22, EN = 23, D4 = 24, D5 = 25, D6 = 26, D7 = 27;
LiquidCrystal lcd(RS, EN, D4, D5, D6, D7);
//LED Pins 
const int RedLED = 12, YellowLED = 11, GreenLED = 10, BlueLED = 9;
const int ledPins[] = {RedLED, YellowLED, GreenLED, BlueLED};
//Pontentiometer PIN - Analog pin for setting aquarium volume
const int TankSetPin= 0;
// LED for reading the ammonia strip
const int ReadingLEDpin= 8; 
// PINS for the buttons 
const int onButtonPin = 7;
const int offButtonPin = 6;
const int resetButtonPin = 5; 
const int PumpRelay = 4; 

//constants 
const unsigned long ReadingInterval = 15UL * 60 * 1000; // 900,000 ms
const unsigned long four_hours = 4UL * 60 * 60 * 1000; // 14,400,000 ms
const unsigned long bounce= 500; 
//variables
unsigned long lastReadingTime=0;
unsigned long now=0;
unsigned long pump_start=0;
unsigned long four_hour_start=0;
unsigned long pump_treat_time=0;
int treatment_counter=0;
int gallons=0;
float old_ammonia_value=0.00;
float new_ammonia_value=0.00; 
bool on_bounce= false; 
bool on_pressed= false; 
bool onReleased = false;
bool four_hour_flag= false;
// setting up the states 

bool aquarium_calibration= false; 


enum class Mode { OFF, IDLE, ACTIVE, ERROR };


Mode state = Mode::OFF;

//volatile bool onPressed = false;


//functions
void adc_init();
unsigned int adc_read(unsigned char adc_channel_num);
void setMode(Mode newMode);
bool initAmmoniaSensor();
void U0init(int U0baud);
void U0putchar(unsigned char U0pdata);
void U0printText(const char *text);
void U0printDecimal(double value);
void showLED(int selectedPin);
void ammonia_read(float* old_ammonia_value, float* new_ammonia_value);
void check_ammonia();
unsigned long pump_calculator(float ammonia, int volume);
void time_stamp();

void setup() {
  
  U0init(9600);
  rtc.begin();
  adc_init(); //start the ADC 

  Wire.begin();
  if (!initAmmoniaSensor()) {
    U0printText("Ammonia sensor setup failed.");
    U0putchar('\n');
    currentState = State::ERROR;
    return;
  }

  lcd.begin(16, 2);
  setMode(Mode::OFF);

  pinMode(onButtonPin, INPUT_PULLUP);
  pinMode(offButtonPin, INPUT_PULLUP);
  pinMode(resetButtonPin, INPUT_PULLUP);
  pinMode(RedLED, OUTPUT);
  pinMode(YellowLED, OUTPUT);
  pinMode(GreenLED, OUTPUT);
  pinMode(BlueLED, OUTPUT);
  pinMode(PumpRelay,OUTPUT);
  pinMode(ReadingLEDpin, OUTPUT);

}

void loop() {
  while(state==Mode::OFF){
    showLED(RedLED);
    if(digitalRead(onButtonPin)==LOW && (millis()-now)>=bounce){
      now=millis();
      state=Mode::IDLE;
      aquarium_calibration= true;
      time_stamp();
      U0printText(" Mode= IDLE, Aquarium Calibration");
      U0putchar('\n');
      lcd.clear();
      lcd.setCursor(0, 0);// move cursor to (0, 0)
      lcd.print("Set Gallons");  
    }
    return;

  }
  while(state==Mode::IDLE){
    showLED(YellowLED);
    if(digitalRead(offButtonPin) == LOW && millis() - now >= bounce) {
      now = millis();
      setMode(Mode::OFF); 
    }
    else if(aquarium_calibration){
      //function conversion from voltage to volume 
      gallons = map(adc_read(0), 0, 1023, 1, 100);
      lcd.setCursor(0,1);
      lcd.print(gallons);
      //function that will print out the volume on the LCD 
      //LCD also displays enter volume and then press on button 
      if(digitalRead(onButtonPin)==LOW && (millis()-now)>=bounce){
        now=millis();
        aquarium_calibration=false;
        U0printText("Aquarium Gallons = ");
        U0printDecimal(gallons);
        U0putchar('\n');
        lcd.clear();
        lcd.setCursor(0,0);
        lcd.print("Idle");
        time_stamp();
        U0printText(" Mode= IDLE");
        U0putchar('\n');
        check_ammonia();
      }
      return;
    }
    else if(digitalRead(onButtonPin) == LOW && millis() - now >= bounce) {
      now = millis();
      check_ammonia();
    } 
    else if (millis() - lastReadingTime >= ReadingInterval) {
      check_ammonia();
    }
    return;
  }
  while (state == Mode::ACTIVE) {
    if (digitalRead(offButtonPin) == LOW) {
      digitalWrite(PumpRelay, LOW);
      now = millis();
      setMode(Mode::OFF);
      U0printText("Pump OFF");
      U0putchar('\n');
      return;
    }
    showLED(GreenLED);
    digitalWrite(PumpRelay, HIGH);
    if (millis() - pump_start >= pump_treat_time) {
      digitalWrite(PumpRelay, LOW);
      treatment_counter++;
      setMode(Mode::IDLE);
      return;
    }
  }
  while(state==Mode::ERROR){
    showLED(BlueLED);
    if(digitalRead(offButtonPin) == LOW && millis() - now >= bounce) {
      now = millis();
      setMode(Mode::OFF);  
    }
    else if (digitalRead(resetButtonPin) == LOW && millis() - now >= bounce) {
      now = millis();
      setMode(Mode::OFF);
    }
  }

} 

void showLED(int selectedPin){
  // Turn all four off first.
  for (int i = 0; i < 4; i++) {
    digitalWrite(ledPins[i], LOW);
  }

  digitalWrite(selectedPin, HIGH);
}

unsigned long pump_calculator(float ammonia, int volume){
  const float ammonia_neutralizer= .005; // amquel recommends dosing .005 ml/gallon for each .01 ppm of ammonia
  const float pump_rate= .05; // peristaltic pump will pump .05 ml/ second on average 
  const float ammonia_factor= ammonia/.01; //take the ammonia value and divide by .01 
  const float dilution_factor=1.0;

  float total_neutralizer = ammonia_neutralizer* ammonia_factor* volume;
  float diluted_total = dilution_factor*total_neutralizer; 
  unsigned long pump_treat_time= (diluted_total/ pump_rate) *1000; // this gives the total time required for the relay to be on to the pump to dose the correct amount in ms 
  return pump_treat_time;
}


void time_stamp() {
  DateTime now = rtc.now();
  String timestamp = now.timestamp(DateTime::TIMESTAMP_TIME);

  for (unsigned int i = 0; i < timestamp.length(); i++) {
    U0putchar(timestamp[i]);
  }
}

void check_ammonia() {
  ammonia_read(&old_ammonia_value, &new_ammonia_value);
  unsigned long reading_time = millis();
  lastReadingTime = reading_time;  // Manual readings reset the 15-minute timer too

  // After four hours, treat the reading as fresh.
  if (four_hour_flag && reading_time - four_hour_start >= four_hours) {
    four_hour_flag = false;
    treatment_counter = 0;
  }
  if (new_ammonia_value < 0.05) {
    return;
  }

  float ammonia_to_treat = new_ammonia_value;

  if (four_hour_flag) {
    // During the window, dose only for an increase since the last reading.
    ammonia_to_treat = new_ammonia_value - old_ammonia_value;
  }

  if (ammonia_to_treat <= 0.0) {
    return;
  }

  if (treatment_counter >= 3) {
    setMode(Mode::ERROR);
    return;
  }

  pump_treat_time = pump_calculator(ammonia_to_treat, gallons);
  setMode(Mode::ACTIVE);
  U0printText("Pump Running ");
  U0putchar('\n');
  lcd.setCursor(0, 1);
  lcd.print("PUMPING");
  pump_start = millis();
  four_hour_start = pump_start;
  four_hour_flag = true;
}

//serial monitor code 
void U0init(int U0baud)
{
 unsigned long FCPU = 16000000;
 unsigned int tbaud;
 tbaud = (FCPU / 16 / U0baud - 1);
 // Same as (FCPU / (16 * U0baud)) - 1;
 *myUCSR0A = 0x20;
 *myUCSR0B = 0x18;
 *myUCSR0C = 0x06;
 *myUBRR0  = tbaud;
}
unsigned char U0kbhit()
{
  return *myUCSR0A & RDA;
}
unsigned char U0getchar()
{
  return *myUDR0;
}

void U0putchar(unsigned char U0pdata)
{
  while((*myUCSR0A & TBE)==0);
  *myUDR0 = U0pdata;
}
//function allows me to print text 
void U0printText(const char *text) {
  for (unsigned int i = 0; text[i] != '\0'; i++) {
    U0putchar(text[i]);
  }
}
//function allows me to print values of variables
void U0printDecimal(double value) {
  char text[48];
  dtostrf(value, 1, 2, text);
  U0printText(text);
}

void ammonia_read(float* old_ammonia_value, float* new_ammonia_value){

  bool success = sensor.readSpectraDataFromSensor();
  if(success){
    float blue = sensor.getBlue();
    float green = sensor.getGreen();
  }
  else {
    state = Mode::ERROR;
    return;
  }
  if (green <= 0.0) {
    U0printText("Card match: Unclassified");
    U0printDecimal(green);
    U0putchar('\n');
  } 
  else {
    *old_ammonia_value= *new_ammonia_value;
    float ratio = blue / green;
    U0printText("Blue / Green= ");
    U0printDecimal(ratio);
    U0putchar('\n');

    if (ratio >= 0.45 && ratio <= 0.50) {
      U0printText("Card match: 0.02 ppm");
      U0putchar('\n');
      *new_ammonia_value= .02;
    } 
    else if (ratio >= 0.69 && ratio <= 0.74) {
      U0printText("Card match: 0.05 ppm");
      U0putchar('\n');
      *new_ammonia_value= .05;
    } 
    else if (ratio >= 1.28 && ratio <= 1.38) {
      U0printText("Card match: 0.20 ppm");
      U0putchar('\n');
      *new_ammonia_value= .02;
    } 
    else if (ratio >= 7.80 && ratio <= 9.20) {
      U0printText("Card match: 0.50 ppm");
      U0putchar('\n');
      *new_ammonia_value= .50;
    } 
    else {
     U0printText("Card match: Unclassified");
     U0putchar('\n');
    }
    U0printText("New ammonia = ");
    U0printDecimal(*new_ammonia_value);
    U0putchar('\n');
    U0printText("Old ammonia = ");
    U0printDecimal(*old_ammonia_value);
    U0putchar('\n');
  }
}

bool initAmmoniaSensor() {
  return sensor.begin() &&
         sensor.powerOn() &&
         sensor.setAutoSmux(AUTOSMUX_18_CHANNELS) &&
         sensor.enableSpectralMeasurement() &&
         sensor.ledOff();
}

void setMode(Mode newMode) {
  const char *label;

  switch (newMode) {
    case Mode::OFF:    label = "OFF";     break;
    case Mode::IDLE:   label = "IDLE";    break;
    case Mode::ACTIVE: label = "ACTIVE";  break;
    case Mode::ERROR:  label = "ERROR";   break;
    default:          label = "UNKNOWN"; break;
  }

  state = newMode;

  time_stamp();
  U0printText(" Mode= ");
  U0printText(label);
  U0putchar('\n');

  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(label);

  if (newMode == Mode::IDLE) {
    lcd.setCursor(0, 1);
    lcd.print("NH4 = ");
    lcd.print(new_ammonia_value, 2);
  }
}

void adc_init(){
  // setup the A register
 // set bit 7 to 1 to enable the ADC 
 *my_ADCSRA |= 0b10000000;
 // clear bit 5 to 0 to disable the ADC trigger mode
 *my_ADCSRA &= 0b11011111;
 // clear bit 3 to 0 to disable the ADC interrupt 
 *my_ADCSRA &= 0b11110111;
 // clear bit 0-2 to 0 to set prescaler selection to slow reading
 *my_ADCSRA &= 0b11111000;
  // setup the B register
// clear bit 3 to 0 to reset the channel and gain bits
 *my_ADCSRB &= 0b11110111; 

 // clear bit 2-0 to 0 to set free running mode
 *my_ADCSRB &= 0b11111000; 
  // setup the MUX Register
 // clear bit 7 to 0 for AVCC analog reference
 *my_ADMUX &= 0b01111111; 
// set bit 6 to 1 for AVCC analog reference
 *my_ADMUX |= 0b01000000; 
  // clear bit 5 to 0 for right adjust result
 *my_ADMUX &= 0b11011111; 

 // clear bit 4-0 to 0 to reset the channel and gain bits
 *my_ADMUX &= 0b11100000; 

}

unsigned int adc_read(unsigned char adc_channel_num){
  // clear the channel selection bits (MUX 4:0)
 *my_ADMUX &= 0b11100000; 

  // clear the channel selection bits (MUX 5) hint: it's not in the ADMUX register
 *my_ADCSRB  &= 0b11110111; 
 
  // set the channel selection bits for channel 0
 *my_ADMUX |= adc_channel_num;

  // set bit 6 of ADCSRA to 1 to start a conversion
 *my_ADCSRA |= 0b01000000; 
  // wait for the conversion to complete
 while((*my_ADCSRA & 0x40) != 0);
  // return the result in the ADC data register and format the data based on right justification (check the lecture slide)
 unsigned int val = (*my_ADC_DATA & 0x03FF);
 return val;
}
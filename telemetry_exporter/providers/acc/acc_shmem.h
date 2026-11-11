#pragma once
#include <windows.h>

// Assetto Corsa Competizione Shared Memory reader interface
// https://www.assettocorsa.net/forum/index.php?threads/acc-shared-memory-documentation.59965/

#define ACC_SHARED_MEMORY_VERSION "v1.8.12"

// ACC shared memory names are wide strings (OpenFileMappingW requires wchar_t*)
#define ACC_PHYSICS L"Local\\acpmf_physics"
#define ACC_GRAPHICS L"Local\\acpmf_graphics"
#define ACC_STATIC L"Local\\acpmf_static"

#pragma pack(push, 4)

// ACC Enums
enum ACC_FLAG_TYPE {
  ACC_NO_FLAG,
  ACC_BLUE_FLAG,
  ACC_YELLOW_FLAG,
  ACC_BLACK_FLAG,
  ACC_WHITE_FLAG,
  ACC_CHECKERED_FLAG,
  ACC_PENALTY_FLAG,
  ACC_GREEN_FLAG,
  ACC_ORANGE_FLAG
};

enum ACC_PENALTY_TYPE {
  ACC_None,
  ACC_DriveThrough_Cutting,
  ACC_StopAndGo_10_Cutting,
  ACC_StopAndGo_20_Cutting,
  ACC_StopAndGo_30_Cutting,
  ACC_Disqualified_Cutting,
  ACC_RemoveBestLaptime_Cutting,
  ACC_DriveThrough_PitSpeeding,
  ACC_StopAndGo_10_PitSpeeding,
  ACC_StopAndGo_20_PitSpeeding,
  ACC_StopAndGo_30_PitSpeeding,
  ACC_Disqualified_PitSpeeding,
  ACC_RemoveBestLaptime_PitSpeeding,
  ACC_Disqualified_IgnoredMandatoryPit,
  ACC_PostRaceTime,
  ACC_Disqualified_Trolling,
  ACC_Disqualified_PitEntry,
  ACC_Disqulified_PitExit,
  ACC_Disqualified_Wrongway,
  ACC_DriveThrough_IgnoredDriverStint,
  ACC_Disqualified_IgnoredDriverStint,
  ACC_Disqualified_ExceededDriverStintLimit
};

// int underlying type: `session` is read straight from ACC's memory, and a value
// outside these enumerators (a session type a later ACC adds) must still be a
// valid value for ACCProvider to map to SESSION_UNKNOWN. Same size as before.
enum ACC_SESSION_TYPE : int {
  ACC_UNKNOWN = -1,
  ACC_PRACTICE,
  ACC_QUALIFY,
  ACC_RACE,
  ACC_HOTLAP,
  ACC_TIMEATTACK,
  ACC_DRIFT,
  ACC_DRAG,
  ACC_HOTSTINT,
  ACC_HOTSTINT_SUPERPOLE
};

enum ACC_STATUS { ACC_OFF, ACC_REPLAY, ACC_LIVE, ACC_PAUSE };

enum ACC_WHEELS_TYPE {
  ACC_FrontLeft,
  ACC_FrontRight,
  ACC_RearLeft,
  ACC_RearRight
};

enum ACC_TRACK_GRIP_STATUS {
  ACC_GREEN,
  ACC_FAST,
  ACC_OPTIMUM,
  ACC_GREASY,
  ACC_DAMP,
  ACC_WEP,
  ACC_FLOODED
};

enum ACC_RAIN_INTENSITY {
  ACC_NO_RAIN,
  ACC_DRIZZLE,
  ACC_LIGHT_RAIN,
  ACC_MEDIUM_RAIN,
  ACC_HEAVY_RAIN,
  ACC_THUNDERSTORM,
};

// Physics shared memory
// The following members change at each graphic step. They all refer to the
// player’s car. IMPORTANT: not all the members are implemented in this
// interface

struct SPageFilePhysics {
  int packetId;       // Current step index
  float gas;          // Gas pedal input value (from -0 to 1.0)
  float brake;        // Brake pedal input value (from -0 to 1.0)
  float fuel;         // Fuel amount remaining in liters (ACC's docs say kg; measured in game)
  int gear;           // Current gear
  int rpm;            // Engine rpm
  float steerAngle;   // Sterring input value (from -1.0 to 1.0)
  float speedKmh;     // Speed in km/h
  float velocity[3];  // Car velocity vector in global coordinates (m/s)
  float accG[3];      // Car acceleration vector in global coordinates
  float wheelSlip[4]; // Tyre slip for each tyre  [FL, FR, RL, RR]
  float
      wheelLoad[4]; // (Field not used. DO NOT REMOVE to keep memory alignment)
  float wheelPressure[4];     // Tyre pressure [FL, FR, RL, RR]
  float wheelAngularSpeed[4]; // Wheel angular speed in rad/s  [FL, FR, RL, RR]
  float tyreWear[4]; // (Field not used. DO NOT REMOVE to keep memory alignment)
  float tyreDirtyLevel[4];      // (Field not used. DO NOT REMOVE to keep memory
                                // alignment)
  float tyreCoreTemperature[4]; // Tyre rubber core temperature [FL, FR, RL, RR]
  float
      camberRAD[4]; // (Field not used. DO NOT REMOVE to keep memory alignment)
  float suspensionTravel[4]; // Suspension travel [FL, FR, RL, RR]
  float drs;     // (Field not used. DO NOT REMOVE to keep memory alignment)
  float tc;      // TC in action
  float heading; // Car yaw orientation
  float pitch;   // Car pitch orientation
  float roll;    // Car roll orientation
  int cgHeight;  // (Field not used. DO NOT REMOVE to keep memory alignment)
  float carDamage[5]; // Car damage: front 0, rear 1, left 2, right 3, centre 4
  int numberOfTyresOut; // (Field not used. DO NOT REMOVE to keep memory
                        // alignment)
  int pitLimiterOn;     // Pit limiter on
  float kersCharge;  // (Field not used. DO NOT REMOVE to keep memory alignment)
  float kersInput;   // (Field not used. DO NOT REMOVE to keep memory alignment)
  float abs;         // ABS in action
  int autoShifterOn; // Automatic transmission on
  float
      rideHeight[2]; // (Field not used. DO NOT REMOVE to keep memory alignment)
  float turboBoost;  // Car turbo level
  float ballast;     // (Field not used. DO NOT REMOVE to keep memory alignment)
  float airDensity;  // (Field not used. DO NOT REMOVE to keep memory alignment)
  float airTemp;     // Air temperature
  float roadTemp;    // Road temperature
  float localAngularVel[3]; // Car angular velocity vector in local coordinates
  float finalFF;            // Force feedback signal
  float performaceMeter;    // (Field not used. DO NOT REMOVE to keep memory
                            // alignment)
  int engineBrake; // (Field not used. DO NOT REMOVE to keep memory alignment)
  int ersRecoveryLevel; // (Field not used. DO NOT REMOVE to keep memory
                        // alignment)
  int ersPowerLevel; // (Field not used. DO NOT REMOVE to keep memory alignment)
  int ersHeatCharging; // (Field not used. DO NOT REMOVE to keep memory
                       // alignment)
  int ersIsCharging; // (Field not used. DO NOT REMOVE to keep memory alignment)
  float
      kersCurrentKJ; // (Field not used. DO NOT REMOVE to keep memory alignment)
  int drsAvailable;  // (Field not used. DO NOT REMOVE to keep memory alignment)
  int drsEnabled;    // (Field not used. DO NOT REMOVE to keep memory alignment)
  float brakeTemp[4]; // Brake discs temperatures [FL, FR, RL, RR]
  float clutch;       // Clutch input value (from -0 to 1.0)
  float
      tyreTempI[4]; // (Field not used. DO NOT REMOVE to keep memory alignment)
  float
      tyreTempM[4]; // (Field not used. DO NOT REMOVE to keep memory alignment)
  float
      tyreTempO[4]; // (Field not used. DO NOT REMOVE to keep memory alignment)
  int isAIControlled;            // Car is controlled by the AI
  float tyreContactPoint[4][3];  // Tyre contact point global coordinates [FL,
                                 // FR, RL, RR] [x,y,z]
  float tyreContactNormal[4][3]; // Tyre contact normal [FL, FR, RL, RR] [x,y,z]
  float tyreContactHeading[4]
                          [3]; // Tyre contact heading [FL, FR, RL, RR] [x,y,z]
  float brakeBias;             // Front brake bias, see Appendix 4
  float localVelocity[3];      // Car velocity vector in local coordinates
  int P2PActivation; // (Field not used. DO NOT REMOVE to keep memory alignment)
  int P2PStatus;     // (Field not used. DO NOT REMOVE to keep memory alignment)
  float
      currentMaxRpm; // (Field not used. DO NOT REMOVE to keep memory alignment)
  float mz[4];       // (Field not used. DO NOT REMOVE to keep memory alignment)
  float fx[4];       // (Field not used. DO NOT REMOVE to keep memory alignment)
  float fy[4];       // (Field not used. DO NOT REMOVE to keep memory alignment)
  float slipRatio[4]; // Tyre slip ratio [FL, FR, RL, RR]
  float slipAngle[4]; // Tyre slip angle [FL, FR, RL, RR] in radians
  int tcinAction;  // (Field not used. DO NOT REMOVE to keep memory alignment)
  int absInAction; // (Field not used. DO NOT REMOVE to keep memory alignment)
  float suspensionDamage[4]; // (Field not used. DO NOT REMOVE to keep memory
                             // alignment)
  float tyteTemp[4]; // (Field not used. DO NOT REMOVE to keep memory alignment)
  float waterTemp;   // Water temperature
  float brakePressure[4]; // Brake pressure [FL, FR, RL, RR] see Appendix 2
  int frontbrakeCompund;  // Brake pad compund front
  int rearBrakeCompound;  // Brake pad compund rear
  float padLife[4];       // Brake pad wear [FL, FR, RL, RR]
  float discLife[4];      // Brake disc wear [FL, FR, RL, RR]
  int ignitionOn;         // Ignition switch set to on?
  int starterEngineOn;    // Starter Switch set to on?
  int isEngineRunning;    // Engine running?
};

struct SPageFileGraphic {
  int packetId;
  ACC_STATUS status;
  ACC_SESSION_TYPE session;
  wchar_t currentTime[15]; // current lap time in wide character
  wchar_t lastTime[15];    // last lap time in wide character
  wchar_t bestTime[15];    // best lap time in wide character
  wchar_t split[15];       // last slip time in wide character
  int completedLaps;
  int position;
  int iCurrentTime; // current lap time in ms
  int iLastTime;    // last lap time in ms
  int iBestTime;    // best lap time in ms
  int iSplitTime;   // last slip time in ms
  // float sessionTimeLeft; //  REMOVED: seems to not be implemented
  float distanceTraveled;
  int isInPit; // car is pitting (pit crew working on car)
  int currentSectorIndex;
  int lastSectorTime;          // last sector time in ms
  int numberOfLaps;            // field not used. kept for memory alignment
  wchar_t tyreCompound[33];    // tyre compound used
  float replayTimeMultiplier;  // field not used. DON'T REMOVE
  float normalizedCarPosition; // car position on track spline (0.0 start to 1.0
                               // finish)
  int activeCars;              // numbers of cars on track
  float carCoordinates[60][3]; // coordinates of cars on track
  int carID[60];               // ID of cars on track
  int playerCarID;             // player car ID
  float penaltyTime;
  ACC_FLAG_TYPE flag;
  ACC_PENALTY_TYPE penalty;
  int idealLineOn;           // ideal line on
  int isInPitLane;           // car is in pit lane
  float surfaceGrip;         // ideal line friction coef
  int isMandatoryPitDone;    // mandatory pit stop is completed
  float windSpeed;           // wind speed in m/s
  float windDirection;       // wind direction in radians
  int isSetupMenuVisible;    // car is working on setup
  int mainDisplayIndex;      // current car main display index, see Appendix 1
  int secondaryDisplayIndex; // current car secondary display index
  int TC;                    // traction control level
  int TCCUT;                 // traction control cut level
  int EngineMap;             // current engine map
  int ABS;                   // ABS level
  float fuelXLap;            // average fuel consumed per lap in liters
  int rainLights;            // rain lights on
  int flashingLights;        // flashing lights on
  int lightsStage;           // current lights stage
  float exhaustTemperature;  // exhaust temperature
  int wiperLV;               // current wiper stage;
  int driverStintTotalTimeLeft; // Time the driver is allowed to drive/race (ms)
  int diverStintTimeLeft; // Time the driver is allowed to drive/stint (ms)
  int rainTyres;          // are rain tyres equipped
  int sessionIndex;
  float usedFuel;               // Used fuel since last time refueling
  wchar_t deltaLapTime[15];     // Delta time in wide character
  int iDeltaLapTime;            // Delta time in ms
  wchar_t estimatedLapTime[15]; // estimated lap time in wide character
  int iEstimatedLapTime;        // estimated lap time in ms
  int isDeltaPositive;          // delta positive (1) or negative (0)
  int iSplit;                   // last split in ms
  int isValidLap;               // check if lap is valid for timing;
  float fuelEstimatedLaps;      // laps posible with current fuel level
  wchar_t trackStatus[33];      // staus of track
  int missingMandatoryPits;     // mandatory pitstops the player still has to do
  float clock;                  // time of day in seconds
  int directionLightsLeft;      // is blinker left on
  int directionLightsRight;     // is blinker right on
  int GlobalYellow;             // yellow flag is out;
  int GlobalYellow1;            // yellow flag in Sector 1 is out?
  int GlobalYellow2;            // yellow flag in Sector 2 is out?
  int GlobalYellow3;            // yellow flag in Sector 3 is out?
  int GlobalWhite;              // white flag is out?
  int GlobalGreen;              // green flag is out?
  int GlobalRed;                // red flag is out?
  int mdfTyreSet;               // # of tyre set on MFD
  float mfdFuelToAdd;           // how much fuel to add on the MFD
  float mfdTyrePressureLF;      // front left tyre pressure on MFD
  float mfdTyrePressureRF;      // front right tyre pressure on MFD
  float mfdTyrePressureLR;      // rear left tyre pressure on MFD
  float mfdTyrePressureRR;      // rear right tyre pressure on MFD
  ACC_TRACK_GRIP_STATUS trackGripStatus;   // See enums ACC_TRACK_GRIP_STATUS
  ACC_RAIN_INTENSITY rainIntensity;        // See enums ACC_RAIN_INTENSITY
  ACC_RAIN_INTENSITY rainIntensityIn10min; // See enums ACC_RAIN_INTENSITY
  ACC_RAIN_INTENSITY rainIntensityIn30min; // See enums ACC_RAIN_INTENSITY
  int currentTyreSet;                      // current tyre set
  int strategyTyreSet;                     // next tyre set per strategy
  int gapAhead;                            // distance in ms to car in front
  int gapBehind;                           // distance in ms to car behind
};

struct SPageFileStatic {
  wchar_t smVersion[15]; // shared memory version
  wchar_t acVersion[15]; // Assetto Corsa version
  int numberOfSessions; // number of sessions
  int numCars; // number of cars
  wchar_t carModel[33]; // Player car model see Appendix 2
  wchar_t track[33]; // Track name
  wchar_t playerName[33]; // Player name
  wchar_t playerSurname[33]; // Player surname
  wchar_t playerNick[33]; // Player nickname
  int sectorCount; // number of sectors on track
  float maxTorque; // Field not used. DO NOT REMOVE to keep memory alignment
  float maxPower;  // Field not used. DO NOT REMOVE to keep memory alignment
  int maxRpm;      // Maximum RPM
  int maxFuel;     // Maximum fuel capacity
  float suspensionMaxTravel[4]; // Field not used. DO NOT REMOVE to keep memory alignment
  float tyreRadius[4];           // Field not used. DO NOT REMOVE to keep memory
  float maxTurboBoost;          // Field not used. DO NOT REMOVE to keep memory alignment
  float deprecated_1;           // Field not used. DO NOT REMOVE to keep memory alignment
  float deprecated_2;           // Field not used. DO NOT REMOVE to keep memory alignment
  int penaltiesEnabled;         // penalties enabled
  float aidFuelRate;            // fuel consumption rate
  float aidTireRate;             // tire wear rate
  float aidMechanicalDamage;     // mechanical damage rate
  float allowTyreBlankets;          // allow tyre blankets
  float aidStability;                // stability control used
  int aidAutoClutch;                 // auto clutch used
  int aidAutoBlip;                   // always true in ACC
  int hasDRS;                        // Field not used. DO NOT REMOVE to keep memory alignment
  int hasERS;                        // Field not used. DO NOT REMOVE to keep memory alignment
  int hasKERS;                       // Field not used. DO NOT REMOVE to keep memory alignment
  float kersMaxJ;                      // Field not used. DO NOT REMOVE to keep memory alignment
  int engineBrakeSettingsCount;      // Field not used. DO NOT REMOVE to keep memory
  int ersPowerControllerCount;      // Field not used. DO NOT REMOVE to keep memory alignment
  float trackSplineLength; // Field not used. DO NOT REMOVE to keep memory alignment
  wchar_t trackConfiguration; // Track configuration name
  float ersMaxJ; // Field not used. DO NOT REMOVE to keep memory alignment
  int isTimedRace; // Field not used. DO NOT REMOVE to keep memory alignment
  int hasExtraLap; // Field not used. DO NOT REMOVE to keep memory alignment
  wchar_t carSkin[33]; // Field not used. DO NOT REMOVE to keep memory alignment
  int reversedGridPositions; // Field not used. DO NOT REMOVE to keep memory alignment
  int pitWindowStart; // Pit window opening time
  int pitWindowEnd;   // Pit window closing time
  int isOnline; // is a multiplayer session
  wchar_t dryTyresName[33]; // name of dry tyres
  wchar_t wetTyresName[33]; // name of wet tyres
};

#pragma pack(pop)
#ifndef MYWLAN_MOMENTARY_SWITCH
#define MYWLAN_MOMENTARY_SWITCH


// ***************** pins fuer wake-up ******************

// taster gegen 3V3, aktiv HIGH. braucht einen externen pull-down widerstand 
// fuer light sleep ist GPIO_NUM_0 in setup() fest eingetragen, bei aenderungen beides anpassen 
#define WAKEUP_PIN        GPIO_NUM_0
#define YES 1 
#define NO 0

#endif
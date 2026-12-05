#ifndef CUSTOM_PDO_NAME_H
#define CUSTOM_PDO_NAME_H

//-------------------------------------------------------------------//
//                                                                   //
//     This file has been created by the Easy Configurator tool      //
//                                                                   //
//     Easy Configurator project SENM3DX.prj
//                                                                   //
//-------------------------------------------------------------------//


#define CUST_BYTE_NUM_OUT	6
#define CUST_BYTE_NUM_IN	33
#define TOT_BYTE_NUM_ROUND_OUT	8
#define TOT_BYTE_NUM_ROUND_IN	36


typedef union												//---- output buffer ----
{
	uint8_t  Byte [TOT_BYTE_NUM_ROUND_OUT];
	struct
	{
		uint8_t     GainX;
		uint8_t     GainY;
		uint8_t     GainZ;
		uint8_t     ChannelEnable;
		uint8_t     CmdMask;
		uint8_t     CmdCounter;
	}Cust;
} PROCBUFFER_OUT;


typedef union												//---- input buffer ----
{
	uint8_t  Byte [TOT_BYTE_NUM_ROUND_IN];
	struct
	{
		float       FieldX;
		float       FieldY;
		float       FieldZ;
		float       Temperature;
		uint16_t    SampleCounter;
		uint16_t    RawX;
		uint16_t    RawY;
		uint16_t    RawZ;
		uint16_t    RawT;
		uint8_t     GainX;
		uint8_t     GainY;
		uint8_t     GainZ;
		uint8_t     ChannelEnable;
		uint8_t     ChipStatus;
		uint8_t     DeviceFlags;
		uint8_t     CmdAck;
	}Cust;
} PROCBUFFER_IN;

#endif
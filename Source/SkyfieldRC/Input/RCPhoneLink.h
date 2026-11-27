// Skyfield RC - phone as a controller. A small web server inside the game: the phone opens the
// controller page (Content/PhoneController) in its browser over Wi-Fi or a USB network (Android USB
// tethering, iPhone Personal Hotspot over USB, adb reverse), and the page sends its sticks back over
// a WebSocket on the same port. No app store, no drivers, nothing installed on the phone.
//
// Protocol (WebSocket, path /ws):
//   phone -> game  binary, 16 bytes: u8 type (1), u8 flags (bit 0: a stick is touched), u16 sequence,
//                  int16 roll, pitch, yaw (-32767..32767), throttle, flap, spoiler (0..32767), little endian
//                  text JSON {"t":"hello","dev":"..."} {"t":"ping","c":ms} {"t":"rtt","ms":n}
//                  {"t":"key","k":"up|down|left|right|ok|back|menu|reset|cam|view|gear|launch|site|pause|hud"}
//                  {"t":"menu","i":n}
//   game -> phone  text JSON {"t":"pong","c":ms} and the game state / telemetry (RCPlayerController)
#pragma once

#include "CoreMinimal.h"
#include "HAL/Runnable.h"
#include "HAL/ThreadSafeBool.h"

class FSocket;
class FRunnableThread;

/** Stick positions as the phone sends them (before rates / expo). */
struct FRCPhoneSticks
{
	float Roll = 0.f;     ///< -1..1, + = right
	float Pitch = 0.f;    ///< -1..1, + = pull
	float Yaw = 0.f;      ///< -1..1, + = right
	float Throttle = 0.f; ///< 0..1
	float Flap = 0.f;     ///< 0..1
	float Spoiler = 0.f;  ///< 0..1
	uint16 Seq = 0;
	bool bTouching = false;
};

/** One of this computer's network addresses the phone can use. */
struct FRCNetAddress
{
	FString Label; ///< "WI-FI", "USB (ANDROID)", "USB (IPHONE)", "ETHERNET", ...
	FString Ip;
};

class SKYFIELDRC_API FRCPhoneLink : public FRunnable
{
public:
	virtual ~FRCPhoneLink() override;

	/** Listens on FirstPort (or the next free one of the 10 after it) on every network. */
	bool StartServer(int32 FirstPort);
	void StopServer();
	bool IsRunning() const { return Thread != nullptr; }
	int32 Port() const { return BoundPort; }

	// ---- game thread
	bool IsConnected() const;
	/** Seconds since the last stick packet (large when none came yet). */
	double PacketAge() const;
	FRCPhoneSticks GetSticks() const;
	FString DeviceName() const;
	/** Round trip phone -> game -> phone as the phone measured it, ms. */
	float RoundTripMs() const;
	/** Key / menu messages since the last call (JSON text). */
	TArray<FString> TakeCommands();
	/** Sends a JSON text message to the connected phone (dropped when none). */
	void SendText(const FString& Json);
	/** Counts connections (a change = a phone (re)connected). */
	int32 ConnectionCount() const;

	/** This computer's IPv4 addresses on networks that are up, labelled (Wi-Fi, USB...). */
	static TArray<FRCNetAddress> LocalAddresses();

	// FRunnable
	virtual uint32 Run() override;
	virtual void Stop() override { bStopping = true; }

private:
	struct FConn
	{
		FSocket* Socket = nullptr;
		int32 Id = 0;
		TArray<uint8> In;
		TArray<uint8> Out;
		TArray<uint8> Fragment; ///< a WebSocket message in several frames
		uint8 FragmentOp = 0;
		bool bWebSocket = false;
		bool bCloseAfterSend = false;
		bool bClosing = false;
		double Opened = 0.0;
		double CloseTime = 0.0;
	};

	bool Service(FConn& C, double Now, bool& bBusy);
	bool ParseHttp(FConn& C);
	bool ParseFrames(FConn& C);
	void HandleMessage(FConn& C, uint8 Op, const TArray<uint8>& Payload);
	void Respond(FConn& C, int32 Code, const FString& Type, const TArray<uint8>& Body);
	void CloseConn(int32 Index);
	FConn* FindConn(int32 Id);

	FSocket* Listener = nullptr;
	FRunnableThread* Thread = nullptr;
	FThreadSafeBool bStopping = false;
	int32 BoundPort = 0;
	FString WebRoot;

	// worker thread only
	TArray<FConn> Conns;
	int32 NextId = 1;
	int32 ActiveId = 0; ///< the phone's WebSocket (the newest one wins)

	// shared, under Lock
	mutable FCriticalSection Lock;
	FRCPhoneSticks Sticks;
	double LastPacket = -1e9;
	bool bConnected = false;
	int32 Connections = 0;
	FString Device;
	float Rtt = 0.f;
	TArray<FString> Commands;
	TArray<uint8> Outbox; ///< ready-made frames for the active WebSocket
};

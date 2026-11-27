#include "Input/RCPhoneLink.h"

#include "Dom/JsonObject.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/RunnableThread.h"
#include "IPAddress.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogRCPhone, Log, All);

namespace
{
constexpr int32 GMaxMessage = 64 * 1024;
constexpr int32 GMaxHeader = 16 * 1024;

ISocketSubsystem* Sockets() { return ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM); }

void AppendUtf8(TArray<uint8>& Out, const FString& S)
{
	const FTCHARToUTF8 U(*S);
	Out.Append(reinterpret_cast<const uint8*>(U.Get()), U.Length());
}

FString FromUtf8(const uint8* Data, int32 Len)
{
	const FUTF8ToTCHAR T(reinterpret_cast<const ANSICHAR*>(Data), Len);
	return FString(T.Length(), T.Get());
}

/** A server frame (never masked). */
void AppendFrame(TArray<uint8>& Out, uint8 Op, const uint8* Data, int32 Len)
{
	Out.Add(0x80 | Op);
	if (Len < 126) Out.Add(static_cast<uint8>(Len));
	else if (Len < 65536)
	{
		Out.Add(126);
		Out.Add(static_cast<uint8>(Len >> 8));
		Out.Add(static_cast<uint8>(Len & 0xFF));
	}
	else
	{
		Out.Add(127);
		for (int32 i = 7; i >= 0; --i) Out.Add(i >= 4 ? 0 : static_cast<uint8>((static_cast<uint32>(Len) >> (i * 8)) & 0xFF));
	}
	if (Len > 0) Out.Append(Data, Len);
}

void AppendText(TArray<uint8>& Out, const FString& S)
{
	TArray<uint8> U;
	AppendUtf8(U, S);
	AppendFrame(Out, 0x1, U.GetData(), U.Num());
}

FString ContentType(const FString& Name)
{
	const FString Ext = FPaths::GetExtension(Name).ToLower();
	if (Ext == TEXT("html")) return TEXT("text/html; charset=utf-8");
	if (Ext == TEXT("js")) return TEXT("text/javascript; charset=utf-8");
	if (Ext == TEXT("css")) return TEXT("text/css; charset=utf-8");
	if (Ext == TEXT("json") || Ext == TEXT("webmanifest")) return TEXT("application/manifest+json");
	if (Ext == TEXT("png")) return TEXT("image/png");
	if (Ext == TEXT("svg")) return TEXT("image/svg+xml");
	if (Ext == TEXT("ico")) return TEXT("image/x-icon");
	return TEXT("application/octet-stream");
}

/** Plain file names only: no folders, no "..". */
bool SafeName(const FString& N)
{
	if (N.IsEmpty() || N.Len() > 64 || N.StartsWith(TEXT("."))) return false;
	for (const TCHAR Ch : N)
	{
		if (!(FChar::IsAlnum(Ch) || Ch == TEXT('.') || Ch == TEXT('-') || Ch == TEXT('_'))) return false;
	}
	return true;
}

int32 FindHeaderEnd(const TArray<uint8>& In)
{
	for (int32 i = 0; i + 3 < In.Num(); ++i)
	{
		if (In[i] == '\r' && In[i + 1] == '\n' && In[i + 2] == '\r' && In[i + 3] == '\n') return i;
	}
	return INDEX_NONE;
}

int16 ReadI16(const uint8* P) { return static_cast<int16>(static_cast<uint16>(P[0]) | (static_cast<uint16>(P[1]) << 8)); }
} // namespace

FRCPhoneLink::~FRCPhoneLink() { StopServer(); }

bool FRCPhoneLink::StartServer(int32 FirstPort)
{
	if (Thread) return true;
	ISocketSubsystem* SS = Sockets();
	if (!SS) return false;
	for (int32 P = FirstPort; P < FirstPort + 10 && !Listener; ++P)
	{
		FSocket* S = SS->CreateSocket(NAME_Stream, TEXT("SkyfieldRC phone link"), false);
		if (!S) return false;
		const TSharedRef<FInternetAddr> Addr = SS->CreateInternetAddr();
		Addr->SetAnyAddress();
		Addr->SetPort(P);
		if (S->Bind(*Addr) && S->Listen(8))
		{
			S->SetNonBlocking(true);
			Listener = S;
			BoundPort = P;
		}
		else SS->DestroySocket(S);
	}
	if (!Listener)
	{
		UE_LOG(LogRCPhone, Warning, TEXT("SkyfieldRC: phone link: no free port at %d-%d"), FirstPort, FirstPort + 9);
		return false;
	}
	WebRoot = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("PhoneController"));
	bStopping = false;
	Thread = FRunnableThread::Create(this, TEXT("SkyfieldRC phone link"), 0, TPri_AboveNormal);
	UE_LOG(LogRCPhone, Display, TEXT("SkyfieldRC: phone link listening on port %d (%s)"), BoundPort, *WebRoot);
	return Thread != nullptr;
}

void FRCPhoneLink::StopServer()
{
	if (Thread)
	{
		bStopping = true;
		Thread->WaitForCompletion();
		delete Thread;
		Thread = nullptr;
	}
	if (Listener)
	{
		Listener->Close();
		Sockets()->DestroySocket(Listener);
		Listener = nullptr;
	}
	FScopeLock L(&Lock);
	bConnected = false;
}

// ------------------------------------------------------------------ game thread

bool FRCPhoneLink::IsConnected() const
{
	FScopeLock L(&Lock);
	return bConnected;
}

double FRCPhoneLink::PacketAge() const
{
	FScopeLock L(&Lock);
	return FPlatformTime::Seconds() - LastPacket;
}

FRCPhoneSticks FRCPhoneLink::GetSticks() const
{
	FScopeLock L(&Lock);
	return Sticks;
}

FString FRCPhoneLink::DeviceName() const
{
	FScopeLock L(&Lock);
	return Device;
}

float FRCPhoneLink::RoundTripMs() const
{
	FScopeLock L(&Lock);
	return Rtt;
}

TArray<FString> FRCPhoneLink::TakeCommands()
{
	FScopeLock L(&Lock);
	TArray<FString> Out = MoveTemp(Commands);
	Commands.Reset();
	return Out;
}

void FRCPhoneLink::SendText(const FString& Json)
{
	FScopeLock L(&Lock);
	if (!bConnected || Outbox.Num() > 256 * 1024) return;
	AppendText(Outbox, Json);
}

int32 FRCPhoneLink::ConnectionCount() const
{
	FScopeLock L(&Lock);
	return Connections;
}

TArray<FRCNetAddress> FRCPhoneLink::LocalAddresses()
{
	TArray<FRCNetAddress> Out;
#if PLATFORM_WINDOWS
	ULONG Size = 32 * 1024;
	TArray<uint8> Buf;
	for (int32 Try = 0; Try < 3; ++Try)
	{
		Buf.SetNumUninitialized(Size);
		const ULONG R = ::GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr,
		                                      reinterpret_cast<IP_ADAPTER_ADDRESSES*>(Buf.GetData()), &Size);
		if (R == ERROR_BUFFER_OVERFLOW) continue;
		if (R != NO_ERROR) return Out;
		break;
	}
	for (IP_ADAPTER_ADDRESSES* A = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(Buf.GetData()); A; A = A->Next)
	{
		if (A->OperStatus != IfOperStatusUp || A->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
		const FString Desc = A->Description ? FString(A->Description) : FString();
		const FString Name = A->FriendlyName ? FString(A->FriendlyName) : FString();
		// virtual switches of VMs, WSL, VPNs: the phone cannot reach those
		if (Desc.Contains(TEXT("Hyper-V")) || Desc.Contains(TEXT("VirtualBox")) || Desc.Contains(TEXT("VMware")) || Name.StartsWith(TEXT("vEthernet"))) continue;
		FString Label;
		if (Desc.Contains(TEXT("Remote NDIS")) || Desc.Contains(TEXT("RNDIS"))) Label = TEXT("USB (ANDROID)");
		else if (Desc.Contains(TEXT("Apple Mobile Device"))) Label = TEXT("USB (IPHONE)");
		else if (A->IfType == IF_TYPE_IEEE80211) Label = TEXT("WI-FI");
		else if (Desc.Contains(TEXT("Bluetooth"))) Label = TEXT("BLUETOOTH");
		else if (A->IfType == IF_TYPE_ETHERNET_CSMACD) Label = TEXT("ETHERNET");
		else Label = TEXT("NETWORK");
		for (IP_ADAPTER_UNICAST_ADDRESS* U = A->FirstUnicastAddress; U; U = U->Next)
		{
			if (!U->Address.lpSockaddr || U->Address.lpSockaddr->sa_family != AF_INET) continue;
			const sockaddr_in* In4 = reinterpret_cast<const sockaddr_in*>(U->Address.lpSockaddr);
			const uint32 Ip = ntohl(In4->sin_addr.s_addr);
			if ((Ip >> 16) == 0xA9FE) continue; // 169.254: no DHCP answer, not usable
			const FString S = FString::Printf(TEXT("%u.%u.%u.%u"), Ip >> 24, (Ip >> 16) & 0xFF, (Ip >> 8) & 0xFF, Ip & 0xFF);
			Out.Add({Label, S});
		}
	}
	// USB first (the most reliable), then Wi-Fi, then the rest
	auto Rank = [](const FRCNetAddress& A) { return A.Label.StartsWith(TEXT("USB")) ? 0 : A.Label == TEXT("WI-FI") ? 1 : 2; };
	Out.StableSort([&Rank](const FRCNetAddress& A, const FRCNetAddress& B) { return Rank(A) < Rank(B); });
#endif
	return Out;
}

// ------------------------------------------------------------------ worker thread

FRCPhoneLink::FConn* FRCPhoneLink::FindConn(int32 Id)
{
	if (Id == 0) return nullptr;
	return Conns.FindByPredicate([Id](const FConn& C) { return C.Id == Id; });
}

void FRCPhoneLink::CloseConn(int32 Index)
{
	FConn& C = Conns[Index];
	if (C.Id == ActiveId)
	{
		ActiveId = 0;
		FScopeLock L(&Lock);
		bConnected = false;
		Outbox.Reset();
		UE_LOG(LogRCPhone, Display, TEXT("SkyfieldRC: phone disconnected"));
	}
	if (C.Socket)
	{
		C.Socket->Close();
		Sockets()->DestroySocket(C.Socket);
	}
	Conns.RemoveAtSwap(Index);
}

uint32 FRCPhoneLink::Run()
{
	ISocketSubsystem* SS = Sockets();
	while (!bStopping)
	{
		bool bPending = false;
		while (Listener->HasPendingConnection(bPending) && bPending)
		{
			const TSharedRef<FInternetAddr> From = SS->CreateInternetAddr();
			FSocket* S = Listener->Accept(*From, TEXT("SkyfieldRC phone client"));
			if (!S) break;
			S->SetNonBlocking(true);
			S->SetNoDelay(true);
			FConn C;
			C.Socket = S;
			C.Id = NextId++;
			C.Opened = FPlatformTime::Seconds();
			Conns.Add(MoveTemp(C));
			bPending = false;
		}
		{
			FScopeLock L(&Lock);
			if (Outbox.Num() > 0)
			{
				if (FConn* A = FindConn(ActiveId)) A->Out.Append(Outbox);
				Outbox.Reset();
			}
		}
		bool bBusy = false;
		const double Now = FPlatformTime::Seconds();
		for (int32 i = Conns.Num() - 1; i >= 0; --i)
		{
			if (!Service(Conns[i], Now, bBusy)) CloseConn(i);
		}
		if (!bBusy)
		{
			// sleep until the phone sends something (or a moment for new connections)
			if (FConn* A = FindConn(ActiveId)) A->Socket->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(2.0));
			else FPlatformProcess::Sleep(0.005f);
		}
	}
	while (Conns.Num() > 0) CloseConn(Conns.Num() - 1);
	return 0;
}

bool FRCPhoneLink::Service(FConn& C, double Now, bool& bBusy)
{
	uint8 Buf[16384];
	for (;;)
	{
		int32 Read = 0;
		if (!C.Socket->Recv(Buf, sizeof(Buf), Read)) return false; // closed or failed
		if (Read <= 0) break;
		bBusy = true;
		if (!C.bClosing) C.In.Append(Buf, Read);
		if (C.In.Num() > 4 * GMaxMessage) return false;
	}
	if (!C.bClosing && C.In.Num() > 0)
	{
		if (!(C.bWebSocket ? ParseFrames(C) : ParseHttp(C))) return false;
	}
	if (C.Out.Num() > 0)
	{
		int32 Sent = 0;
		if (C.Socket->Send(C.Out.GetData(), C.Out.Num(), Sent) && Sent > 0)
		{
			C.Out.RemoveAt(0, Sent, EAllowShrinking::No);
			bBusy = true;
		}
		else if (Sockets()->GetLastErrorCode() != SE_EWOULDBLOCK) return false;
	}
	if (C.bCloseAfterSend && C.Out.Num() == 0 && !C.bClosing)
	{
		// graceful: no more sending, wait for the other side to close
		C.Socket->Shutdown(ESocketShutdownMode::Write);
		C.bClosing = true;
		C.CloseTime = Now;
	}
	if (C.bClosing && Now - C.CloseTime > 2.0) return false;
	if (!C.bWebSocket && !C.bClosing && Now - C.Opened > 20.0) return false; // an idle page request
	return true;
}

void FRCPhoneLink::Respond(FConn& C, int32 Code, const FString& Type, const TArray<uint8>& Body)
{
	const TCHAR* Reason = Code == 200 ? TEXT("OK") : Code == 404 ? TEXT("Not Found") : TEXT("Bad Request");
	AppendUtf8(C.Out, FString::Printf(TEXT("HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %d\r\nCache-Control: no-cache\r\n")
	                                  TEXT("Connection: close\r\n\r\n"),
	                                  Code, Reason, *Type, Body.Num()));
	C.Out.Append(Body);
	C.bCloseAfterSend = true;
}

bool FRCPhoneLink::ParseHttp(FConn& C)
{
	const int32 End = FindHeaderEnd(C.In);
	if (End == INDEX_NONE) return C.In.Num() < GMaxHeader;
	const FString Head = FromUtf8(C.In.GetData(), End);
	C.In.RemoveAt(0, End + 4, EAllowShrinking::No);

	TArray<FString> Lines;
	Head.ParseIntoArray(Lines, TEXT("\r\n"));
	if (Lines.Num() == 0) return false;
	TArray<FString> First;
	Lines[0].ParseIntoArrayWS(First);
	if (First.Num() < 2) return false;
	TMap<FString, FString> H;
	for (int32 i = 1; i < Lines.Num(); ++i)
	{
		FString K, V;
		if (Lines[i].Split(TEXT(":"), &K, &V)) H.Add(K.TrimStartAndEnd().ToLower(), V.TrimStartAndEnd());
	}
	FString Path = First[1];
	Path.Split(TEXT("?"), &Path, nullptr);
	if (First[0] != TEXT("GET"))
	{
		Respond(C, 400, TEXT("text/plain"), TArray<uint8>());
		return true;
	}

	const FString* Upgrade = H.Find(TEXT("upgrade"));
	const FString* Key = H.Find(TEXT("sec-websocket-key"));
	if (Upgrade && Upgrade->ToLower().Contains(TEXT("websocket")) && Key)
	{
		// RFC 6455 handshake
		const FString Accept = *Key + TEXT("258EAFA5-E914-47DA-95CA-C5AB0DC85B11");
		TArray<uint8> Bytes;
		AppendUtf8(Bytes, Accept);
		uint8 Hash[20];
		FSHA1::HashBuffer(Bytes.GetData(), Bytes.Num(), Hash);
		AppendUtf8(C.Out, FString::Printf(TEXT("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n")
		                                  TEXT("Sec-WebSocket-Accept: %s\r\n\r\n"),
		                                  *FBase64::Encode(Hash, 20)));
		C.bWebSocket = true;
		// the newest phone takes over
		if (FConn* Old = FindConn(ActiveId))
		{
			AppendText(Old->Out, TEXT("{\"t\":\"bye\",\"why\":\"Another phone took over\"}"));
			const uint8 Code[2] = {0x03, 0xE8};
			AppendFrame(Old->Out, 0x8, Code, 2);
			Old->bCloseAfterSend = true;
		}
		ActiveId = C.Id;
		{
			FScopeLock L(&Lock);
			bConnected = true;
			++Connections;
			Device.Reset();
			Rtt = 0.f;
			LastPacket = -1e9;
			Sticks = FRCPhoneSticks();
			Outbox.Reset();
		}
		UE_LOG(LogRCPhone, Display, TEXT("SkyfieldRC: phone connected"));
		return C.In.Num() == 0 || ParseFrames(C);
	}

	FString Name = Path.StartsWith(TEXT("/")) ? Path.Mid(1) : Path;
	if (Name.IsEmpty()) Name = TEXT("index.html");
	TArray<uint8> Body;
	if (!SafeName(Name) || !FFileHelper::LoadFileToArray(Body, *(WebRoot / Name), FILEREAD_Silent))
	{
		AppendUtf8(Body, TEXT("Not found"));
		Respond(C, 404, TEXT("text/plain"), Body);
		return true;
	}
	Respond(C, 200, ContentType(Name), Body);
	return true;
}

bool FRCPhoneLink::ParseFrames(FConn& C)
{
	while (C.In.Num() >= 2)
	{
		const uint8 B0 = C.In[0], B1 = C.In[1];
		const bool bFin = (B0 & 0x80) != 0;
		const uint8 Op = B0 & 0x0F;
		if ((B1 & 0x80) == 0) return false; // a client must mask its frames
		uint64 Len = B1 & 0x7F;
		int32 Pos = 2;
		if (Len == 126)
		{
			if (C.In.Num() < 4) return true;
			Len = (static_cast<uint64>(C.In[2]) << 8) | C.In[3];
			Pos = 4;
		}
		else if (Len == 127)
		{
			if (C.In.Num() < 10) return true;
			Len = 0;
			for (int32 i = 0; i < 8; ++i) Len = (Len << 8) | C.In[2 + i];
			Pos = 10;
		}
		if (Len > static_cast<uint64>(GMaxMessage)) return false;
		if (C.In.Num() < Pos + 4 + static_cast<int32>(Len)) return true;
		const uint8 Mask[4] = {C.In[Pos], C.In[Pos + 1], C.In[Pos + 2], C.In[Pos + 3]};
		Pos += 4;
		TArray<uint8> Payload;
		Payload.SetNumUninitialized(static_cast<int32>(Len));
		for (int32 i = 0; i < static_cast<int32>(Len); ++i) Payload[i] = C.In[Pos + i] ^ Mask[i & 3];
		C.In.RemoveAt(0, Pos + static_cast<int32>(Len), EAllowShrinking::No);

		if (Op >= 0x8)
		{
			// control frames
			if (Op == 0x8)
			{
				AppendFrame(C.Out, 0x8, Payload.GetData(), FMath::Min(Payload.Num(), 2));
				C.bCloseAfterSend = true;
				return true;
			}
			if (Op == 0x9) AppendFrame(C.Out, 0xA, Payload.GetData(), Payload.Num());
			continue;
		}
		if (Op == 0x0)
		{
			C.Fragment.Append(Payload);
			if (C.Fragment.Num() > GMaxMessage) return false;
			if (bFin)
			{
				HandleMessage(C, C.FragmentOp, C.Fragment);
				C.Fragment.Reset();
			}
			continue;
		}
		if (!bFin)
		{
			C.FragmentOp = Op;
			C.Fragment = MoveTemp(Payload);
			continue;
		}
		HandleMessage(C, Op, Payload);
	}
	return true;
}

void FRCPhoneLink::HandleMessage(FConn& C, uint8 Op, const TArray<uint8>& P)
{
	if (C.Id != ActiveId) return; // a phone that was taken over
	if (Op == 0x2)
	{
		if (P.Num() < 16 || P[0] != 1) return;
		FRCPhoneSticks S;
		S.bTouching = (P[1] & 1) != 0;
		S.Seq = static_cast<uint16>(P[2] | (P[3] << 8));
		const float K = 1.f / 32767.f;
		S.Roll = FMath::Clamp(ReadI16(&P[4]) * K, -1.f, 1.f);
		S.Pitch = FMath::Clamp(ReadI16(&P[6]) * K, -1.f, 1.f);
		S.Yaw = FMath::Clamp(ReadI16(&P[8]) * K, -1.f, 1.f);
		S.Throttle = FMath::Clamp(ReadI16(&P[10]) * K, 0.f, 1.f);
		S.Flap = FMath::Clamp(ReadI16(&P[12]) * K, 0.f, 1.f);
		S.Spoiler = FMath::Clamp(ReadI16(&P[14]) * K, 0.f, 1.f);
		FScopeLock L(&Lock);
		Sticks = S;
		LastPacket = FPlatformTime::Seconds();
		return;
	}
	if (Op != 0x1) return;
	const FString Msg = FromUtf8(P.GetData(), P.Num());
	TSharedPtr<FJsonObject> J;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Msg), J) || !J.IsValid()) return;
	const FString T = J->GetStringField(TEXT("t"));
	if (T == TEXT("ping"))
	{
		// answered right here, so the phone measures the network, not the frame rate
		AppendText(C.Out, FString::Printf(TEXT("{\"t\":\"pong\",\"c\":%.3f}"), J->GetNumberField(TEXT("c"))));
		return;
	}
	FScopeLock L(&Lock);
	if (T == TEXT("hello")) Device = J->GetStringField(TEXT("dev")).Left(40);
	else if (T == TEXT("rtt")) Rtt = static_cast<float>(J->GetNumberField(TEXT("ms")));
	else if (Commands.Num() < 64) Commands.Add(Msg);
}

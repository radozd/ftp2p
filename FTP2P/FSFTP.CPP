/*
	FTP2P - dual-pane FTP client for MS-DOS
	Copyright (C) 2026 Konstantin Bortnikov

	This file is part of FTP2P.

	FTP2P is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	FTP2P is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with FTP2P. If not, see <https://www.gnu.org/licenses/>.
*/

#include "packet.h"
#include "arp.h"
#include "udp.h"
#include "dns.h"
#include "tcp.h"
#include "tcpsockm.h"

#define _NL_ "\r\n"

#define CONTROL_RECV_SIZE     (512)
#define INBUFSIZE             (512)
#define DATA_RECV_SIZE        (8192)
#define RECV_FILE_BUF_SIZE    (8192)
#define SEND_FILE_BUF_SIZE    (8192)

#define SERVERFILE_MAX_LEN    (512)
#define LOCALFILE_MAX_LEN     (13)
#define SERVER_RESP_MAX_LEN   (160)
#define FTP_REPLY_TEXT_MAX    (1024)

#define UI_LINE_MAX           (256)
#define UI_REMOTE_CWD_MAX     (128)

enum ClientState_t
{
	Uninitialized = 0,
	ServerConnected,
	SentUser,
	UserOkSendPass,
	SentPass,
	CmdLine,

	ListSentPasv,
	ListSentAfterPasv,

	RetrSentPasv,
	RetrSentRest,
	RetrSentAfterPasv,

	StorSentPasv,
	StorSentAfterPasv,

	TransferRecovering,
	CmdSent,
	Closing
};

enum TransferAction_t
{
	TransferActionList,
	TransferActionGet,
	TransferActionPut
};

enum TransferResult_t
{
	TransferInProgress = 0,
	TransferCompleted,
	TransferSocketError,
	TransferFileError,
	TransferAborted,
	TransferTimedOut
};

struct DataBuf
{
	TcpBuffer b;
	uint8_t data[1460];
};

struct FtpTransferContext
{
	char serverFile[SERVERFILE_MAX_LEN];
	char localFile[LOCALFILE_MAX_LEN];
	uint32_t totalBytes;
	uint32_t restartAt;
};

struct FtpReply
{
	uint16_t code;
	bool multiline;
	char lastLine[SERVER_RESP_MAX_LEN];
	char text[FTP_REPLY_TEXT_MAX];
};

struct FtpTimeoutProfile
{
	uint32_t command;
	uint32_t dataIdle;
};

class FtpTransport
{
public:
	FtpTransport();

	bool Init(StatusCallback statusCallback, UiList *remoteList);
	void SetTimeoutProfile(uint32_t commandTimeoutMs, uint32_t dataIdleTimeoutMs);

	bool ConnectAndLogin(void __interrupt __far (*ctrlBreakHandler)(),
						const char *host, uint16_t port, const char *user, const char *pass);
	void Quit();
	bool Shutdown(uint32_t quitTimeoutMs);
	void Cleanup();

	void PollControlSocket(uint32_t timeout);
	bool IsControlClosed();

	bool SetBinaryType();

	bool ReadCwd();
	bool ListCwd();
	bool RefreshList();

	bool ChangeToParentDir();
	bool ChangeWorkingDir(const char *path);
	bool RemoveDir(const char *path);
	bool DeleteFile(const char *path);
	bool MakeDir(const char *path);
	bool RenameItem(const char *fromPath, const char *toPath);

	bool DoGetAndWait(const char *serverFile, const char *localFile, uint32_t totalBytes, uint32_t restartAt = 0);
	bool DoPutAndWait(const char *localFile, const char *serverFile, uint32_t totalBytes);

private:
	FtpTransferContext _activeTransfer;
	char _ftpServer[FTPSERVERNAME_MAX_LEN];
	char _user[USERNAME_MAX_LEN];
	char _password[PASSWORD_MAX_LEN];
	IpAddr_t _ftpServerAddr;

	TcpSocket *_controlSocket;
	TcpSocket *_dataSocket;

	StatusCallback UiStatusCallback;
	UiList *_remoteList;

	ClientState_t _clientState;
	char _lastReplyLine[SERVER_RESP_MAX_LEN];
	char _replyText[FTP_REPLY_TEXT_MAX];
	uint16_t _replyCodeInProgress;

	uint16_t _dataRecvSize;
	uint16_t _recvFileBufSize;
	uint16_t _sendFileBufSize;

	uint8_t *_fileBuffer;
	uint16_t _fileBufferSize;

	uint8_t *_inBuf;
	uint16_t _inBufIndex;
	uint16_t _inBufSearchIndex;

	uint16_t _controlPort;
	uint16_t _ftpServerPort;
	uint16_t _nextDataPort;
	uint16_t _lastReplyCode;

	IpAddr_t _pasvAddr;
	uint16_t _pasvPort;

	uint32_t _connectTimeout;
	FtpTimeoutProfile _timeouts;
	clockTicks_t _lastScenarioActivity;

	bool _multilineResponse;
	bool _stackStarted;
	bool _scenarioFailed;

	void CloseDataSocketsOnly();
	void DestroySockets();

	void SetStatus(char type, const char *fmt, ...);
	void Pulse();
	bool FinalizeTransfer(TransferAction_t action, TransferResult_t result, const char *detail = NULL);
	void SetTransferProgress(bool get, const char *name, uint32_t bytes, uint32_t totalBytes);
	void CheckAbortKey();
	bool IsIdleTimedOut(clockTicks_t lastProgress, uint32_t timeoutMs, const char *statusText);

	bool WaitForReplyAndFinalize(uint32_t timeoutMs, FtpReply *replyOut);
	void ResetReplyState();
	void TouchScenarioActivity();
	void AppendReplyLine(const char *line);
	void SetLocalError(uint16_t code, const char *message);
	void BeginTransferRecovery(uint16_t code, const char *message);
	void FinalizeReply(FtpReply *replyOut);
	bool WaitForStateSet(uint32_t timeoutMs, uint32_t mask0, uint32_t mask1);

	bool SendAndWaitRawEx(const char *verb, const char *arg, FtpReply *replyOut, uint32_t timeoutMs);
	bool SendAndWaitRaw(const char *verb, const char *arg, uint32_t timeoutMs);
	bool BeginScenarioAndWaitEx(uint32_t timeoutMs, void (FtpTransport::*scenarioStarter)(), FtpReply *replyOut);
	bool BeginScenarioAndWait(uint32_t timeoutMs, void (FtpTransport::*scenarioStarter)());

	void ReadConfigParms();
	bool ResolveServer(char *name, IpAddr_t addr);
	bool QueryFeatures(uint32_t timeoutMs);
	bool WaitForLoginState(uint32_t timeoutMs, uint32_t states, const char *waitText, const char *timeoutText);
	bool WaitForGreeting(uint32_t timeoutMs);
	bool LoginWithCredentials(uint32_t timeoutMs);

	bool SendCommandWithState(const char *verb, const char *arg, ClientState_t nextState);
	bool SendPasvCommand(ClientState_t nextState);
	bool SendUserCommand(const char *username);
	bool SendPassCommand(const char *password);
	bool SendStorCommand(ClientState_t nextState);
	bool SendRestCommand(ClientState_t nextState);
	bool SendRetrCommand(ClientState_t nextState);
	bool SendListCommand(ClientState_t nextState);

	void StartList();
	void StartRetrieve();
	void StartStore();
	void StartTransfer(bool get);
	void PrepareTransferContext(const char *serverFile, const char *localFile, uint32_t totalBytes, uint32_t restartAt = 0);
	void ClearTransferContext();
	uint16_t AllocNextEphemeralPort();

	bool ConnectDataSocket();
	void CloseAndFreeDataSocket();

	void ProcessSocketInput();
	int GetLineFromInBuf(char *target, int16_t targetLen);
	bool ParsePASVResponse(char *pos);
	bool HandlePreliminaryReply(ClientState_t replyState);
	void HandlePasvReply(ClientState_t replyState, char *pos);

	bool ReadFileList();
	bool ReceiveFile();
	bool SendFile();

	bool TryParseUnixListLine(char *line, char *nameOut, int nameOutSize, bool &isDir, uint32_t &sizeOut, char *modifyOut, int modifyOutSize);
	bool TryParseDosListLine(char *line, char *nameOut, int nameOutSize, bool &isDir, uint32_t &sizeOut, char *modifyOut, int modifyOutSize);
	void ParseListLine(char *line);
};


FtpTransport::FtpTransport()
{
	_clientState = Uninitialized;

	_controlSocket = NULL;
	_dataSocket = NULL;

	_ftpServer[0] = '\0';
	_ftpServerPort = 0;
	_user[0] = '\0';
	_password[0] = '\0';

	memset(&_activeTransfer, 0, sizeof(FtpTransferContext));
	memset(&_ftpServerAddr, 0, sizeof(IpAddr_t));
	memset(&_pasvAddr, 0, sizeof(IpAddr_t));

	UiStatusCallback = NULL;
	_remoteList = NULL;

	_lastReplyCode = 0;
	_lastReplyLine[0] = '\0';
	_replyText[0] = '\0';
	_replyCodeInProgress = 0;
	_multilineResponse = false;
	_stackStarted = false;
	_scenarioFailed = false;

	_inBuf = NULL;
	_inBufIndex = 0;
	_inBufSearchIndex = 0;

	_dataRecvSize = DATA_RECV_SIZE;
	_recvFileBufSize = RECV_FILE_BUF_SIZE;
	_sendFileBufSize = SEND_FILE_BUF_SIZE;
	_fileBuffer = NULL;
	_fileBufferSize = 0;

	_controlPort = 0;
	_nextDataPort = 0;
	_pasvPort = 0;

	_connectTimeout = 15000ul;
	SetTimeoutProfile(15000ul, 120000ul);
}

bool FtpTransport::Init(StatusCallback statusCallback, UiList *remoteList)
{
	UiStatusCallback = statusCallback;
	_remoteList = remoteList;

	_inBuf = (uint8_t *)malloc(INBUFSIZE);
	if( _inBuf == NULL )
	{
		printf("Not enough free memory\n");
		return false;
	}

	return true;
}

bool FtpTransport::ConnectAndLogin(void __interrupt __far (*ctrlBreakHandler)(),
	const char *host, uint16_t port, const char *user, const char *pass)
{
	CopyTrunc(_ftpServer, sizeof(_ftpServer), host);
	_ftpServerPort = port;
	CopyTrunc(_user, sizeof(_user), user);
	CopyTrunc(_password, sizeof(_password), pass);

	if( Utils::parseEnv() != 0 )
	{
		printf("Could not parse mTCP environment\n");
		return false;
	}

	printf("mTCP environment ok\n");
	ReadConfigParms();

	_fileBufferSize = (_recvFileBufSize > _sendFileBufSize ? _recvFileBufSize : _sendFileBufSize) + 1;
	_fileBuffer = (uint8_t *)malloc(_fileBufferSize);
	if( _fileBuffer == NULL )
	{
		printf("Not enough free memory\n");
		return false;
	}

	if( Utils::initStack(2, 10, ctrlBreakHandler, ctrlBreakHandler) )
	{
		printf("Could not start TCP/IP\n");
		return false;
	}
	_stackStarted = true;

	printf("Resolving server %s:%u\n", _ftpServer, _ftpServerPort);
	if( !ResolveServer(_ftpServer, _ftpServerAddr) )
	{
		printf("Error resolving FTP address\n");
		return false;
	}

	_controlSocket = TcpSocketMgr::getSocket();
	_dataSocket = NULL;

	if( _controlSocket == NULL )
	{
		printf("Could not allocate TCP sockets\n");
		return false;
	}

	int8_t rc = _controlSocket->setRecvBuffer(CONTROL_RECV_SIZE);
	if( rc )
	{
		printf("Could not allocate control receive buffer\n");
		return false;
	}

	srand((unsigned)time(NULL));
	_controlPort = 1024 + (rand() % 1024);
	_nextDataPort = 4096 + (rand() % 20480);

	printf("Opening control connection to %d.%d.%d.%d:%u with local port %u\n",
		_ftpServerAddr[0], _ftpServerAddr[1], _ftpServerAddr[2], _ftpServerAddr[3],
		_ftpServerPort, _controlPort);

	rc = _controlSocket->connect(_controlPort, _ftpServerAddr, _ftpServerPort, _connectTimeout);
	if( rc != 0 )
	{
		printf("Could not connect to FTP server\n");
		return false;
	}

	if( !WaitForGreeting(_timeouts.command) )
	{
		printf("Failed to wait for FTP greeting\n");
		return false;
	}

	if( !LoginWithCredentials(_timeouts.command) )
	{
		printf("Failed to login\n");
		return false;
	}

	printf("Login accepted\n");

	//QueryFeatures(_timeouts.command);

	if( !SetBinaryType() )
	{
		printf("Could not set binary transfer mode\n");
		return false;
	}

	return true;
}

void FtpTransport::Cleanup()
{
	DestroySockets();

	if( _inBuf )
	{
		free(_inBuf);
		_inBuf = NULL;
	}
	if( _fileBuffer )
	{
		free(_fileBuffer);
		_fileBuffer = NULL;
	}

	if( _stackStarted )
	{
		Utils::endStack();
		_stackStarted = false;
	}
}

void FtpTransport::CloseDataSocketsOnly()
{
	if( _dataSocket != NULL )
		CloseAndFreeDataSocket();
}

void FtpTransport::DestroySockets()
{
	CloseDataSocketsOnly();

	if( _controlSocket != NULL )
	{
		_controlSocket->close();
		TcpSocketMgr::freeSocket(_controlSocket);
		_controlSocket = NULL;
	}
}

void FtpTransport::PollControlSocket(uint32_t timeout)
{
	if( _controlSocket == NULL || _inBuf == NULL )
		return;

	clockTicks_t start = TIMER_GET_CURRENT();

	while( true )
	{
		PACKET_PROCESS_SINGLE;
		Arp::driveArp();
		Tcp::drivePackets();

		int rc = _controlSocket->recv(_inBuf + _inBufIndex, (INBUFSIZE - _inBufIndex));
		if( rc > -1 )
			_inBufIndex += rc;

		ProcessSocketInput();

		if( Timer_diff(start, TIMER_GET_CURRENT()) * TIMER_TICK_LEN > timeout )
			break;
	}
}

bool FtpTransport::IsControlClosed()
{
	return !_controlSocket || _controlSocket->isRemoteClosed();
}

void FtpTransport::Quit()
{
	Shutdown(_timeouts.command < 1500ul ? _timeouts.command : 1500ul);
}

bool FtpTransport::Shutdown(uint32_t quitTimeoutMs)
{
	g_ctrlBreakDetected = false;
	CloseDataSocketsOnly();

	if( _controlSocket == NULL )
		return true;

	ResetReplyState();
	if( !SendCommandWithState("QUIT", NULL, CmdSent) )
		return false;

	if( quitTimeoutMs == 0 )
		return true;

	if( !WaitForStateSet(quitTimeoutMs, (1ul << Closing) | (1ul << CmdLine), 0ul) )
		return false;

	return true;
}

void FtpTransport::SetTimeoutProfile(uint32_t commandTimeoutMs, uint32_t dataIdleTimeoutMs)
{
	_timeouts.command = commandTimeoutMs;
	_timeouts.dataIdle = dataIdleTimeoutMs;
}

void FtpTransport::SetStatus(char type, const char *fmt, ...)
{
	if( !UiStatusCallback )
		return;

	char tmp[160];
	va_list ap;

	va_start(ap, fmt);
	SprintfTruncV(tmp, sizeof(tmp), fmt, ap);
	va_end(ap);

	UiStatusCallback(type, tmp);
}

void FtpTransport::Pulse()
{
	static const char s[] = { 0xB0, 0xB1, 0xB2, 0xDB, 0xB2, 0xB1 };
	static unsigned i = 0;
	static char st[2] = { '\0', '\0' };

	static clockTicks_t last = 0;
	clockTicks_t now = TIMER_GET_CURRENT();

	uint32_t elapsed = (uint32_t)(Timer_diff(last, now) * TIMER_TICK_LEN);
	if( elapsed >= 200 )
	{
		last = now;
		st[0] = s[i++ % 6];
		UiStatusCallback('S', st);
	}
}

bool FtpTransport::FinalizeTransfer(TransferAction_t action, TransferResult_t result, const char *detail)
{
	const char *actionText = "";

	switch( action )
	{
	case TransferActionList: actionText = "Listing"; break;
	case TransferActionGet: actionText = "GET"; break;
	case TransferActionPut: actionText = "PUT"; break;
	default: actionText = "Transfer"; break;
	}

	switch( result )
	{
	case TransferCompleted:
		return true;

	case TransferSocketError:
		SetStatus('E', "%s aborted due to socket error", actionText);
		break;

	case TransferFileError:
		if( detail != NULL && detail[0] != '\0' )
			SetStatus('E', "%s aborted due to filesystem error: %s", actionText, detail);
		else
			SetStatus('E', "%s aborted due to filesystem error", actionText);
		break;

	case TransferAborted:
		SetStatus('W', "%s cancelled by user", actionText);
		break;

	case TransferTimedOut:
		SetStatus('W', "%s aborted due to timeout", actionText);
		break;

	default:
		SetStatus('E', "%s aborted due to unknown error", actionText);
		break;
	}

	return false;
}

void FtpTransport::SetTransferProgress(bool get, const char *name, uint32_t bytes, uint32_t totalBytes)
{
	char shown[32];
	CropLeft(shown, sizeof(shown), name ? name : "");

	char sizebuf[32];
	FormatSize(sizebuf, sizeof(sizebuf), bytes);

	if( totalBytes == 0 )
	{
		SetStatus('T', "%s %s : %s", get ? "GET":"PUT", shown, sizebuf);
		return;
	}

	char totalbuf[32];
	FormatSize(totalbuf, sizeof(totalbuf), totalBytes);

	uint32_t percent;
	if( bytes >= totalBytes )
		percent = 100u;
	else if( totalBytes >= 100u )
		percent = bytes / (totalBytes / 100u);
	else
		percent = (bytes * 100u) / totalBytes;

	if( percent > 100u )
		percent = 100u;

	SetStatus('T', "%s %s : %s/%s %3lu%%", get ? "GET":"PUT", shown, sizebuf, totalbuf, percent);
}

void FtpTransport::CheckAbortKey()
{
	if( g_ctrlBreakDetected )
		return;

	if( biosIsKeyReady() )
	{
		uint16_t key = biosKeyRead();
		if( key == 27 || key == 0x011B || key == 0x0100 )
			g_ctrlBreakDetected = true;
	}
}

bool FtpTransport::IsIdleTimedOut(clockTicks_t lastProgress, uint32_t timeoutMs, const char *statusText)
{
	if( timeoutMs == 0 )
		return false;

	if( Timer_diff(lastProgress, TIMER_GET_CURRENT()) * TIMER_TICK_LEN > timeoutMs )
	{
		SetStatus('W', "%s", statusText ? statusText : "Timeout");
		return true;
	}

	return false;
}

bool FtpTransport::SetBinaryType()
{
	return SendAndWaitRaw("TYPE", "I", _timeouts.command);
}

bool FtpTransport::ReadCwd()
{
	FtpReply reply;
	if( !SendAndWaitRawEx("PWD", NULL, &reply, _timeouts.command) )
		return false;
	if( reply.code != 257 )
		return false;

	char tmp[SERVER_RESP_MAX_LEN];
	CopyTrunc(tmp, sizeof(tmp), reply.lastLine);
	char *p1 = strchr(tmp, '"');
	if( p1 == NULL )
		return false;
	char *p2 = strchr(p1 + 1, '"');
	if( p2 == NULL )
		return false;

	*p2 = '\0';
	_remoteList->SetCwd(p1 + 1);
	return true;
}

bool FtpTransport::ListCwd()
{
	FtpReply reply;
	if( !BeginScenarioAndWaitEx(_timeouts.command, &FtpTransport::StartList, &reply) )
		return false;
	return reply.code < 400u;
}

bool FtpTransport::RefreshList()
{
	if( !ReadCwd() )
		return false;
	return ListCwd();
}

bool FtpTransport::ChangeToParentDir()
{
	return SendAndWaitRaw("CDUP", NULL, _timeouts.command);
}

bool FtpTransport::ChangeWorkingDir(const char *path)
{
	return SendAndWaitRaw("CWD", path, _timeouts.command);
}

bool FtpTransport::RemoveDir(const char *path)
{
	return SendAndWaitRaw("RMD", path, _timeouts.command);
}

bool FtpTransport::DeleteFile(const char *path)
{
	return SendAndWaitRaw("DELE", path, _timeouts.command);
}

bool FtpTransport::MakeDir(const char *path)
{
	return SendAndWaitRaw("MKD", path, _timeouts.command);
}

bool FtpTransport::RenameItem(const char *fromPath, const char *toPath)
{
	FtpReply reply;

	if( !SendAndWaitRawEx("RNFR", fromPath, &reply, _timeouts.command) )
		return false;
	if( reply.code != 350u )
		return false;

	if( !SendAndWaitRawEx("RNTO", toPath, &reply, _timeouts.command) )
		return false;

	return reply.code < 400u;
}

bool FtpTransport::DoGetAndWait(const char *serverFile, const char *localFile, uint32_t totalBytes, uint32_t restartAt)
{
	if( restartAt > 0 && (totalBytes == 0 || restartAt >= totalBytes) )
	{
		SetLocalError(501, "Invalid restart offset for GET");
		return false;
	}

	PrepareTransferContext(serverFile, localFile, totalBytes, restartAt);
	bool rc = BeginScenarioAndWait(_timeouts.command, &FtpTransport::StartRetrieve);
	if( !rc )
		ClearTransferContext();
	return rc;
}

bool FtpTransport::DoPutAndWait(const char *localFile, const char *serverFile, uint32_t totalBytes)
{
	PrepareTransferContext(serverFile, localFile, totalBytes, 0);
	bool rc = BeginScenarioAndWait(_timeouts.command, &FtpTransport::StartStore);
	if( !rc )
		ClearTransferContext();
	return rc;
}

bool FtpTransport::WaitForReplyAndFinalize(uint32_t timeoutMs, FtpReply *replyOut)
{
	if( !WaitForStateSet(timeoutMs, (1ul << CmdLine), 0ul) )
		return false;

	FinalizeReply(replyOut);
	return !_scenarioFailed;
}

void FtpTransport::ResetReplyState()
{
	_lastReplyCode = 0;
	_lastReplyLine[0] = '\0';
	_replyText[0] = '\0';
	_replyCodeInProgress = 0;
	_multilineResponse = false;
	_scenarioFailed = false;
	TouchScenarioActivity();
}

void FtpTransport::TouchScenarioActivity()
{
	_lastScenarioActivity = TIMER_GET_CURRENT();
}

void FtpTransport::AppendReplyLine(const char *line)
{
	if( line == NULL )
		return;

	if( _replyText[0] != '\0' )
		strncat(_replyText, "\n", sizeof(_replyText) - 1u - strlen(_replyText));

	strncat(_replyText, line, sizeof(_replyText) - 1u - strlen(_replyText));
	_replyText[sizeof(_replyText) - 1u] = '\0';
}

void FtpTransport::SetLocalError(uint16_t code, const char *message)
{
	char line[SERVER_RESP_MAX_LEN];

	_scenarioFailed = true;
	_lastReplyCode = code;
	SprintfTrunc(line, sizeof(line), "FTP error %u (%s)", code, message);
	CopyTrunc(_lastReplyLine, sizeof(_lastReplyLine), line);
	CopyTrunc(_replyText, sizeof(_replyText), line);
	_clientState = CmdLine;
	TouchScenarioActivity();

	SetStatus('E', "%s", message);
}

void FtpTransport::BeginTransferRecovery(uint16_t code, const char *message)
{
	char line[SERVER_RESP_MAX_LEN];

	_scenarioFailed = true;
	_lastReplyCode = code;
	SprintfTrunc(line, sizeof(line), "FTP error %u (%s)", code, message);
	CopyTrunc(_lastReplyLine, sizeof(_lastReplyLine), line);
	CopyTrunc(_replyText, sizeof(_replyText), line);

	_clientState = TransferRecovering;
	g_ctrlBreakDetected = false;
	TouchScenarioActivity();

	SetStatus('E', "%s", message);
}

void FtpTransport::FinalizeReply(FtpReply *replyOut)
{
	if( replyOut == NULL )
		return;

	replyOut->code = _lastReplyCode;
	replyOut->multiline = (strchr(_replyText, '\n') != NULL);
	CopyTrunc(replyOut->lastLine, sizeof(replyOut->lastLine), _lastReplyLine);
	CopyTrunc(replyOut->text, sizeof(replyOut->text), _replyText);
}

bool FtpTransport::WaitForStateSet(uint32_t timeoutMs, uint32_t mask0, uint32_t mask1)
{
	TouchScenarioActivity();

	while( true )
	{
		CheckAbortKey();
		PollControlSocket(50);
		if( IsControlClosed() )
			return false;

		if( _clientState < 32 )
		{
			uint32_t bit = 1ul << (unsigned)_clientState;
			if( mask0 & bit )
				return true;
		}
		else
		{
			uint32_t bit2 = 1ul << ((unsigned)_clientState - 32u);
			if( mask1 & bit2 )
				return true;
		}

		if( Timer_diff(_lastScenarioActivity, TIMER_GET_CURRENT()) * TIMER_TICK_LEN > timeoutMs )
		{
			if( _clientState == TransferRecovering )
			{
				SetStatus('E', "FTP transfer recovery timed out");
				_clientState = CmdLine;
				return false;
			}

			SetStatus('W', "Timeout");
			return false;
		}
		if( g_ctrlBreakDetected )
		{
			g_ctrlBreakDetected = false;

			if( _clientState == TransferRecovering )
			{
				DestroySockets();
				SetLocalError(421, "FTP session aborted");
				return false;
			}

			SetStatus('W', "Abort");
			return false;
		}

		Pulse();
	}
}

bool FtpTransport::SendAndWaitRawEx(const char *verb, const char *arg, FtpReply *replyOut, uint32_t timeoutMs)
{
	g_ctrlBreakDetected = false;
	ResetReplyState();
	if( !SendCommandWithState(verb, arg, CmdSent) )
	{
		FinalizeReply(replyOut);
		return false;
	}
	return WaitForReplyAndFinalize(timeoutMs, replyOut);
}

bool FtpTransport::SendAndWaitRaw(const char *verb, const char *arg, uint32_t timeoutMs)
{
	FtpReply reply;
	if( !SendAndWaitRawEx(verb, arg, &reply, timeoutMs) )
		return false;
	return reply.code < 400u;
}

bool FtpTransport::BeginScenarioAndWaitEx(uint32_t timeoutMs, void (FtpTransport::*scenarioStarter)(), FtpReply *replyOut)
{
	g_ctrlBreakDetected = false;
	ResetReplyState();
	(this->*scenarioStarter)();
	if( _clientState == CmdLine && _lastReplyCode >= 400u )
	{
		FinalizeReply(replyOut);
		return false;
	}
	return WaitForReplyAndFinalize(timeoutMs, replyOut);
}

bool FtpTransport::BeginScenarioAndWait(uint32_t timeoutMs, void (FtpTransport::*scenarioStarter)())
{
	FtpReply reply;
	if( !BeginScenarioAndWaitEx(timeoutMs, scenarioStarter, &reply) )
		return false;
	return reply.code < 400u;
}

void FtpTransport::ReadConfigParms()
{
	char tmp[10];
	long val;

	Utils::openCfgFile();

	if( Utils::getAppValue("FTP_CONNECT_TIMEOUT", tmp, 10) == 0 &&
		((val = atol(tmp)) > 0) && (val <= 4294967L) )
	{
		_connectTimeout = (uint32_t)val * 1000ul;
	}

	if( Utils::getAppValue("FTP_TCP_BUFFER", tmp, 10) == 0 &&
		((val = atol(tmp)) >= 512) && (val <= 16384) )
	{
		_dataRecvSize = (uint16_t)val;
	}

	if( Utils::getAppValue("FTP_FILE_BUFFER", tmp, 10) == 0 &&
		((val = atol(tmp)) >= 512) && (val <= 32768) )
	{
		_recvFileBufSize = (uint16_t)val;
	}

	if( Utils::getAppValue("FTP_SEND_FILE_BUFFER", tmp, 10) == 0 &&
		((val = atol(tmp)) >= 512) && (val <= 16384) )
	{
		_sendFileBufSize = (uint16_t)val;
	}

	if( Utils::getAppValue("FTP_DATA_IDLE_TIMEOUT", tmp, 10) == 0 &&
		((val = atol(tmp)) > 0) && (val <= 4294967L) )
	{
		_timeouts.dataIdle = (uint32_t)val * 1000ul;
	}

	Utils::closeCfgFile();
}

bool FtpTransport::ResolveServer(char *name, IpAddr_t addr)
{
	int8_t rc = Dns::resolve(name, addr, 1);
	if( rc < 0 )
		return false;

	while( true )
	{
		if( !Dns::isQueryPending() || g_ctrlBreakDetected )
			break;
		PACKET_PROCESS_SINGLE;
		Arp::driveArp();
		Dns::drivePendingQuery();
	}

	rc = Dns::resolve(name, addr, 0);
	if( rc != 0 )
		return false;

	return true;
}

static bool FtpPromptForConsolePassword(char *buf, size_t bufSize)
{
	if( buf == NULL || bufSize == 0 )
		return false;

	printf("Password: ");
	fflush(stdout);

	if( fgets(buf, (int)bufSize, stdin) == NULL )
	{
		buf[0] = '\0';
		return false;
	}

	TrimRight(buf);
	return buf[0] != '\0';
}

bool FtpTransport::QueryFeatures(uint32_t timeoutMs)
{
	FtpReply reply;
	if( !SendAndWaitRawEx("FEAT", NULL, &reply, timeoutMs) )
		return false;

	printf("%s\n", reply.text);

	return (reply.code == 211) || (reply.code == 500) || (reply.code == 502) || (reply.code == 530);
}

bool FtpTransport::WaitForLoginState(uint32_t timeoutMs, uint32_t states, const char *waitText, const char *timeoutText)
{
	if( waitText && waitText[0] )
		printf(waitText);

	if( WaitForStateSet(timeoutMs, states, 0ul) )
		return true;

	if( timeoutText && timeoutText[0] )
		printf(timeoutText);

	return false;
}

bool FtpTransport::WaitForGreeting(uint32_t timeoutMs)
{
	if( !WaitForLoginState(timeoutMs,
			(1ul << ServerConnected) | (1ul << CmdLine) | (1ul << UserOkSendPass) | (1ul << Closing),
			NULL,
			NULL) )
	{
		printf("Greeting wait timeout, last reply code=%u line=%s\n", _lastReplyCode, _lastReplyLine);
		return false;
	}

	if( _clientState == Closing )
	{
		printf("Server closed connection\n");
		return false;
	}

	return true;
}

bool FtpTransport::LoginWithCredentials(uint32_t timeoutMs)
{
	char prompt[PASSWORD_MAX_LEN];
	const char *user = _user;
	const char *password = _password;

	if( _clientState == CmdLine )
		return true;

	if( user[0] == '\0' )
	{
		printf("No user specified, trying anonymous login\n");
		user = "anonymous";
		password = "ftp2p@anonymous";
	}

	printf("Sending USER %s\n", user);
	if( !SendUserCommand(user) )
		return false;

	if( !WaitForLoginState(timeoutMs,
			(1ul << CmdLine) | (1ul << UserOkSendPass) | (1ul << Closing),
			NULL,
			"Timeout waiting for USER response\n") )
	{
		return false;
	}

	if( _clientState == Closing )
	{
		printf("Server closed after USER\n");
		return false;
	}

	if( _lastReplyCode == 230 )
		return true;

	if( _lastReplyCode != 331 )
	{
		printf("Login failed, server replied %u\n", _lastReplyCode);
		return false;
	}

	if( _user[0] != '\0' && password[0] == '\0' )
	{
		if( !FtpPromptForConsolePassword(prompt, sizeof(prompt)) )
		{
			printf("Server requires password; none provided\n");
			return false;
		}

		password = prompt;
	}

	if( password[0] == '\0' )
	{
		printf("Server requires password; none provided\n");
		return false;
	}

	printf("Sending PASS ******\n");
	if( !SendPassCommand(password) )
		return false;

	if( !WaitForLoginState(timeoutMs,
			(1ul << CmdLine) | (1ul << Closing),
			NULL,
			"Timeout waiting for PASS response\n") )
		return false;

	if( _lastReplyCode != 230 )
	{
		if( _user[0] == '\0' )
			printf("Anonymous login failed, server replied %u\n", _lastReplyCode);
		else
			printf("Login failed, server replied %u\n", _lastReplyCode);
		return false;
	}

	return true;
}

bool FtpTransport::SendCommandWithState(const char *verb, const char *arg, ClientState_t nextState)
{
	if( _controlSocket == NULL )
	{
		SetLocalError(421, "Control socket is closed");
		return false;
	}

	char out[SERVERFILE_MAX_LEN + 16];
	if( arg && *arg != '\0' )
	{
		if( strlen(verb) + 1u + strlen(arg) + 2u >= sizeof(out) )
		{
			char buf[64];
			SprintfTrunc(buf, sizeof(buf), "FTP command too long: %s", verb);
			SetLocalError(553, buf);
			return false;
		}
		SprintfTrunc(out, sizeof(out), "%s %s" _NL_, verb, arg);
	}
	else
	{
		SprintfTrunc(out, sizeof(out), "%s" _NL_, verb);
	}

	uint16_t out_len = (uint16_t)strlen(out);
	clockTicks_t start = TIMER_GET_CURRENT();
	uint16_t sent_total = 0;

	while( sent_total < out_len )
	{
		uint16_t remaining = (uint16_t)(out_len - sent_total);
		int16_t sent = _controlSocket->send((uint8_t *)out + sent_total, remaining);
		if( sent < 0 )
		{
			char buf[64];
			SprintfTrunc(buf, sizeof(buf), "Failed to send FTP command: %s", verb);
			SetLocalError(421, buf);
			return false;
		}

		if( sent > 0 )
		{
			sent_total += (uint16_t)sent;
			TouchScenarioActivity();
		}

		if( sent_total >= out_len )
			break;

		PACKET_PROCESS_SINGLE;
		Arp::driveArp();
		Tcp::drivePackets();
		Pulse();

		if( IsControlClosed() )
		{
			SetLocalError(421, "Control socket closed while sending FTP command");
			return false;
		}

		if( _timeouts.command != 0 && Timer_diff(start, TIMER_GET_CURRENT()) * TIMER_TICK_LEN > _timeouts.command )
		{
			char buf[64];
			SprintfTrunc(buf, sizeof(buf), "Timeout sending FTP command: %s", verb);
			SetLocalError(421, buf);
			return false;
		}
	}

	_clientState = nextState;
	return true;
}

bool FtpTransport::SendPasvCommand(ClientState_t nextState)
{
	return SendCommandWithState("PASV", NULL, nextState);
}

bool FtpTransport::SendUserCommand(const char *username)
{
	if( username == NULL || *username == '\0' )
	{
		printf("You need to enter a username\n");
		return false;
	}
	return SendCommandWithState("USER", username, SentUser);
}

bool FtpTransport::SendPassCommand(const char *password)
{
	if( password == NULL || *password == '\0' )
	{
		printf("You need to enter a password\n");
		return false;
	}
	return SendCommandWithState("PASS", password, SentPass);
}

bool FtpTransport::SendStorCommand(ClientState_t nextState)
{
	const char *filename = _activeTransfer.localFile;

	if( *_activeTransfer.serverFile != 0 )
		filename = _activeTransfer.serverFile;

	return SendCommandWithState("STOR", filename, nextState);
}

bool FtpTransport::SendRestCommand(ClientState_t nextState)
{
	char offset[16];
	SprintfTrunc(offset, sizeof(offset), "%lu", _activeTransfer.restartAt);
	return SendCommandWithState("REST", offset, nextState);
}

bool FtpTransport::SendRetrCommand(ClientState_t nextState)
{
	return SendCommandWithState("RETR", _activeTransfer.serverFile, nextState);
}

bool FtpTransport::SendListCommand(ClientState_t nextState)
{
	return SendCommandWithState("LIST", NULL, nextState);
}

void FtpTransport::StartList()
{
	SendPasvCommand(ListSentPasv);
}

void FtpTransport::StartRetrieve()
{
	StartTransfer(true);
}

void FtpTransport::StartStore()
{
	StartTransfer(false);
}

void FtpTransport::StartTransfer(bool get)
{
	SendPasvCommand(get ? RetrSentPasv : StorSentPasv);
}

void FtpTransport::PrepareTransferContext(const char *serverFile, const char *localFile, uint32_t totalBytes, uint32_t restartAt)
{
	if( serverFile != NULL )
		CopyTrunc(_activeTransfer.serverFile, sizeof(_activeTransfer.serverFile), serverFile);
	else
		_activeTransfer.serverFile[0] = '\0';

	if( localFile != NULL )
		CopyTrunc(_activeTransfer.localFile, sizeof(_activeTransfer.localFile), localFile);
	else
		_activeTransfer.localFile[0] = '\0';

	_activeTransfer.totalBytes = totalBytes;
	_activeTransfer.restartAt = restartAt;
}

void FtpTransport::ClearTransferContext()
{
	_activeTransfer.serverFile[0] = '\0';
	_activeTransfer.localFile[0] = '\0';
	_activeTransfer.totalBytes = 0;
	_activeTransfer.restartAt = 0;
}

uint16_t FtpTransport::AllocNextEphemeralPort()
{
	uint16_t port = _nextDataPort;
	_nextDataPort = (((_nextDataPort - 4096) + 1) % 20480) + 4096;
	return port;
}

bool FtpTransport::ConnectDataSocket()
{
	_dataSocket = TcpSocketMgr::getSocket();
	if( _dataSocket == NULL )
	{
		ClearTransferContext();
		return false;
	}

	int8_t rc = _dataSocket->setRecvBuffer(_dataRecvSize);
	if( rc )
	{
		CloseAndFreeDataSocket();
		return false;
	}

	uint16_t port = AllocNextEphemeralPort();

	rc = _dataSocket->connect(port, _pasvAddr, _pasvPort, _connectTimeout);
	if( rc != 0 )
	{
		CloseAndFreeDataSocket();
		return false;
	}

	return true;
}

void FtpTransport::CloseAndFreeDataSocket()
{
	if( _dataSocket != NULL )
	{
		_dataSocket->close();
		TcpSocketMgr::freeSocket(_dataSocket);
		_dataSocket = NULL;
	}
}

bool FtpTransport::HandlePreliminaryReply(ClientState_t replyState)
{
	switch( replyState )
	{
	case RetrSentAfterPasv:
		return ReceiveFile();

	case StorSentAfterPasv:
		return SendFile();

	case ListSentAfterPasv:
		return ReadFileList();

	default:
		return true;
	}
}

void FtpTransport::HandlePasvReply(ClientState_t replyState, char *pos)
{
	if( !ParsePASVResponse(pos) )
	{
		SetLocalError(425, "Unable to parse PASV response");
		return;
	}

	if( replyState == ListSentPasv || replyState == RetrSentPasv || replyState == StorSentPasv )
	{
		if( !ConnectDataSocket() )
		{
			SetLocalError(425, "Error connecting data socket");
			return;
		}
	}

	switch( replyState )
	{
	case ListSentPasv:
		SendListCommand(ListSentAfterPasv);
		break;
	case RetrSentPasv:
		if( _activeTransfer.restartAt > 0 )
			SendRestCommand(RetrSentRest);
		else
			SendRetrCommand(RetrSentAfterPasv);
		break;
	case StorSentPasv:
		SendStorCommand(StorSentAfterPasv);
		break;
	default:
		_clientState = CmdLine;
		break;
	}
}

void FtpTransport::ProcessSocketInput()
{
	char buf[SERVER_RESP_MAX_LEN];

	if( _inBufIndex == 0 )
		return;

	int rc = GetLineFromInBuf(buf, SERVER_RESP_MAX_LEN);
	if( rc == 0 )
		return;
	if( rc < 0 )
		SetStatus('W', "Response overflowed the buffer");

	Pulse();
	CopyTrunc(_lastReplyLine, sizeof(_lastReplyLine), buf);
	AppendReplyLine(buf);
	TouchScenarioActivity();

	if( strlen(buf) < 3 )
		return;

	if( !(isdigit((unsigned char)buf[0]) && isdigit((unsigned char)buf[1]) && isdigit((unsigned char)buf[2])) )
		return;

	uint16_t code = (uint16_t)((buf[0] - '0') * 100 + (buf[1] - '0') * 10 + (buf[2] - '0'));
	ClientState_t reply_state = _clientState;

	if( (strlen(buf) > 3) && (buf[3] == '-') && !_multilineResponse )
	{
		_multilineResponse = true;
		_replyCodeInProgress = code;
		return;
	}

	if( _multilineResponse )
	{
		if( (strlen(buf) > 3) && (buf[3] == ' ') && (code == _replyCodeInProgress) )
		{
			_multilineResponse = false;
			_lastReplyCode = code;
		}
		else
		{
			return;
		}
	}
	else
	{
		_lastReplyCode = code;
	}

	if( reply_state == RetrSentRest && _lastReplyCode >= 200u &&
		_lastReplyCode < 400u && _lastReplyCode != 350u )
	{
		_scenarioFailed = true;
		SetStatus('E', "Server did not accept REST");
		_clientState = CmdLine;
		CloseDataSocketsOnly();
		return;
	}

	char token[30];
	char *pos = Utils::getNextToken(buf, token, 30);

	switch( _lastReplyCode )
	{
	case 110:
	case 120:
		break;

	case 125:
	case 150:
		if( !HandlePreliminaryReply(reply_state) )
		{
			CloseDataSocketsOnly();
			BeginTransferRecovery(426, "Local data transfer failed");
		}
		break;

	case 200:
		_clientState = CmdLine;
		break;

	case 202:
	case 211:
	case 212:
	case 213:
	case 214:
	case 215:
		_clientState = CmdLine;
		break;

	case 220:
		_clientState = ServerConnected;
		break;

	case 221:
		_clientState = Closing;
		break;

	case 225:
	case 226:
		_clientState = CmdLine;
		break;

	case 227:
		HandlePasvReply(reply_state, pos);
			break;

	case 230:
	case 250:
	case 257:
		_clientState = CmdLine;
		break;

	case 331:
		_clientState = UserOkSendPass;
		break;

	case 332:
		_clientState = CmdLine;
		break;

	case 350:
		if( reply_state == RetrSentRest )
			SendRetrCommand(RetrSentAfterPasv);
		else
			_clientState = CmdLine;
		break;

	case 421:
		_clientState = Closing;
		break;

	case 425:
		_clientState = CmdLine;
		break;

	case 426:
		if( reply_state != TransferRecovering )
			_clientState = CmdLine;
		break;

	case 450:
	case 451:
	case 452:
	case 500:
	case 501:
	case 502:
	case 503:
	case 504:
	case 530:
	case 550:
	case 551:
	case 552:
	case 553:
		_clientState = CmdLine;
		break;

	default:
		if( _lastReplyCode >= 400u && _lastReplyCode < 600u )
			_clientState = CmdLine;
		else
			SetStatus('W', "Unrecognized response from server");
		break;
	}

	if( _clientState == CmdLine )
		CloseDataSocketsOnly();
}

int FtpTransport::GetLineFromInBuf(char *target, int16_t targetLen)
{
	int i;
	for( i = _inBufSearchIndex; (i < (_inBufIndex - 1)) && (i < (targetLen - 1)); i++ )
	{
		if( _inBuf[i] == '\r' && _inBuf[i + 1] == '\n' )
		{
			memcpy(target, _inBuf, i);
			target[i] = '\0';

			memmove(_inBuf, _inBuf + i + 2, (_inBufIndex - (i + 2)));
			_inBufIndex = _inBufIndex - (i + 2);
			_inBufSearchIndex = 0;
			return 1;
		}
	}

	if( i < targetLen - 1 )
	{
		_inBufSearchIndex = i;
		return 0;
	}

	CopyDataTrunc(target, (size_t)targetLen, (const char *)_inBuf, (size_t)(targetLen - 1));

	memmove(_inBuf, _inBuf + (targetLen - 1), (_inBufIndex - (targetLen - 1)));
	_inBufIndex = _inBufIndex - (targetLen - 1);
	_inBufSearchIndex = 0;
	return -1;
}

bool FtpTransport::ParsePASVResponse(char *pos)
{
	while( *pos && !isdigit((unsigned char)*pos) )
		pos++;

	if( *pos == '\0' )
	{
		_pasvAddr[0] = _pasvAddr[1] = _pasvAddr[2] = _pasvAddr[3] = 0;
		_pasvPort = 0;
		return false;
	}

	unsigned int t0, t1, t2, t3, t4, t5;
	int rc = sscanf(pos, "%u,%u,%u,%u,%u,%u", &t0, &t1, &t2, &t3, &t4, &t5);
	if( rc != 6 || t0 > 255u || t1 > 255u || t2 > 255u || t3 > 255u ||
		t4 > 255u || t5 > 255u || ((t4 << 8) + t5) == 0u )
	{
		_pasvAddr[0] = _pasvAddr[1] = _pasvAddr[2] = _pasvAddr[3] = 0;
		_pasvPort = 0;
		return false;
	}

	if( (t0 != _ftpServerAddr[0]) || (t1 != _ftpServerAddr[1]) || (t2 != _ftpServerAddr[2]) || (t3 != _ftpServerAddr[3]) )
		SetStatus('W', "Found a third party address on the PASV response. Ignoring it.");

	Ip::copy(_pasvAddr, _ftpServerAddr);
	_pasvPort = (t4 << 8) + t5;

	return true;
}

bool FtpTransport::ReadFileList()
{
	TransferResult_t result = TransferInProgress;
	int bytes_read;
	char line[UI_LINE_MAX];
	unsigned line_len = 0;
	clockTicks_t last_progress = TIMER_GET_CURRENT();

	if( _dataSocket == NULL )
	{
		ClearTransferContext();
		return false;
	}

	_remoteList->Clear();
	_remoteList->SetFreeBytes(-1);

	if( strlen(_remoteList->GetCwd()) > 1 )
		_remoteList->Add("..", 'p', 0, "");

	while( result == TransferInProgress )
	{
		CheckAbortKey();
		if( g_ctrlBreakDetected )
		{
			SetStatus('W', "Cancelling...");
			result = TransferAborted;
			break;
		}

		PACKET_PROCESS_SINGLE;
		Arp::driveArp();
		Tcp::drivePackets();

		if( IsControlClosed() )
		{
			result = TransferSocketError;
			break;
		}

		if( _dataSocket->isRemoteClosed() )
		{
			TouchScenarioActivity();
			result = TransferCompleted;
		}

		while( (bytes_read = _dataSocket->recv(_fileBuffer, _fileBufferSize - 1)) != 0 )
		{
			if( bytes_read < 0 )
			{
				result = TransferSocketError;
				break;
			}

			last_progress = TIMER_GET_CURRENT();

			TouchScenarioActivity();
			for( int i = 0; i < bytes_read && !_remoteList->IsTruncated(); i++ )
			{
				char ch = (char)_fileBuffer[i];
				if( ch == '\r' )
					continue;

				if( ch == '\n' )
				{
					line[line_len] = '\0';
					if( line_len > 0 )
						ParseListLine(line);
					line_len = 0;
					continue;
				}

				if( line_len < sizeof(line) - 1 )
					line[line_len++] = ch;
			}

			Pulse();
		}

		if( result == TransferInProgress &&
			IsIdleTimedOut(last_progress, _timeouts.dataIdle, "Listing timed out waiting for more data") )
		{
			result = TransferTimedOut;
			break;
		}
	}

	if( line_len > 0 && !_remoteList->IsTruncated() )
	{
		line[line_len] = '\0';
		ParseListLine(line);
	}

	_remoteList->UpdateEncoding();

	CloseAndFreeDataSocket();
	return FinalizeTransfer(TransferActionList, result);
}

static bool ShouldUpdateProgress(clockTicks_t &lastTick, uint32_t &lastBytes, uint32_t bytesNow)
{
	if( bytesNow <= lastBytes )
		return false;

	clockTicks_t now = TIMER_GET_CURRENT();

	if( lastBytes == 0 )
	{
		lastBytes = bytesNow;
		lastTick = now;
		return true;
	}

	if( bytesNow - lastBytes >= 32768ul )
	{
		lastBytes = bytesNow;
		lastTick = now;
		return true;
	}

	uint32_t elapsed = (uint32_t)(Timer_diff(lastTick, now) * TIMER_TICK_LEN);
	if( elapsed >= 500 )
	{
		lastBytes = bytesNow;
		lastTick = now;
		return true;
	}

	return false;
}

bool FtpTransport::ReceiveFile()
{
	const char *target_filename = _activeTransfer.localFile;
	uint32_t total_received = _activeTransfer.restartAt;
	uint16_t bytes_read = 0;
	uint16_t bytes_to_read = _recvFileBufSize;
	clockTicks_t last_tick = 0;
	uint32_t last_bytes = _activeTransfer.restartAt;
	TransferResult_t result = TransferInProgress;

	if( _dataSocket == NULL )
	{
		ClearTransferContext();
		return false;
	}
	if( *target_filename == '\0' )
		target_filename = _activeTransfer.serverFile;

	FILE *target_file = fopen(target_filename, _activeTransfer.restartAt > 0 ? "r+b" : "wb");
	if( target_file == NULL )
	{
		SetStatus('E', "Error opening file %s for writing", target_filename);
		CloseAndFreeDataSocket();
		ClearTransferContext();
		return false;
	}

	if( _activeTransfer.restartAt > 0 )
	{
		if( fseek(target_file, 0L, SEEK_END) != 0 ||
			(uint32_t)ftell(target_file) != _activeTransfer.restartAt ||
			fseek(target_file, (long)_activeTransfer.restartAt, SEEK_SET) != 0 )
		{
			SetStatus('E', "Local file changed; cannot resume GET");
			fclose(target_file);
			CloseAndFreeDataSocket();
			ClearTransferContext();
			return false;
		}
	}

	clockTicks_t start = TIMER_GET_CURRENT();
	clockTicks_t last_progress = start;

	while( result == TransferInProgress )
	{
		CheckAbortKey();
		if( g_ctrlBreakDetected )
		{
			SetStatus('W', "Cancelling...");
			result = TransferAborted;
			break;
		}

		PACKET_PROCESS_SINGLE;
		Arp::driveArp();
		Tcp::drivePackets();

		if( IsControlClosed() )
		{
			result = TransferSocketError;
			break;
		}

		if( _dataSocket->isRemoteClosed() )
		{
			TouchScenarioActivity();
			result = TransferCompleted;
		}

		int16_t recv_rc;
		while( (recv_rc = _dataSocket->recv(_fileBuffer + bytes_read, bytes_to_read)) != 0 )
		{
			if( recv_rc < 0 )
			{
				result = TransferSocketError;
				break;
			}

			TouchScenarioActivity();
			last_progress = TIMER_GET_CURRENT();
			total_received += recv_rc;
			bytes_read += recv_rc;
			bytes_to_read -= recv_rc;

			if( bytes_to_read == 0 )
			{
				int rc = fwrite(_fileBuffer, bytes_read, 1, target_file);
				if( rc != 1 )
				{
					result = TransferFileError;
					break;
				}

				bytes_to_read = _recvFileBufSize;
				bytes_read = 0;

				if( !g_ctrlBreakDetected && ShouldUpdateProgress(last_tick, last_bytes, total_received) )
					SetTransferProgress(true, target_filename, total_received, _activeTransfer.totalBytes);
			}

			Pulse();
		}

		if( result == TransferInProgress &&
			IsIdleTimedOut(last_progress, _timeouts.dataIdle, "Transfer timed out waiting for more data") )
		{
			result = TransferTimedOut;
			break;
		}
	}

	if( result == TransferCompleted && bytes_read )
	{
		int rc = fwrite(_fileBuffer, bytes_read, 1, target_file);
		if( rc != 1 )
			result = TransferFileError;
	}

	if( result == TransferCompleted && _activeTransfer.totalBytes > 0 && total_received != _activeTransfer.totalBytes )
	{
		SetStatus('E', "GET size mismatch: expected %lu bytes, received %lu bytes", _activeTransfer.totalBytes, total_received);
		result = TransferSocketError;
	}

	if( result == TransferCompleted && total_received > 0 )
		SetTransferProgress(true, target_filename, total_received, _activeTransfer.totalBytes);

	if( fclose(target_file) != 0 && result == TransferCompleted )
		result = TransferFileError;
	CloseAndFreeDataSocket();

	bool ok = FinalizeTransfer(TransferActionGet, result, target_filename);
	ClearTransferContext();

	return ok;
}

bool FtpTransport::SendFile()
{
	const char *source_filename = _activeTransfer.localFile;
	uint32_t total_sent = 0;
	clockTicks_t last_tick = 0;
	uint32_t last_bytes = 0;
	DataBuf *buf = NULL;
	TransferResult_t result = TransferInProgress;

	if( _dataSocket == NULL )
	{
		ClearTransferContext();
		return false;
	}

	FILE *source_file = fopen(source_filename, "rb");
	if( source_file == NULL )
	{
		SetStatus('E', "Error opening file %s for reading", source_filename);
		CloseAndFreeDataSocket();
		ClearTransferContext();
		return false;
	}

	setvbuf(source_file, (char *)_fileBuffer, _IOFBF, _sendFileBufSize);
	clockTicks_t start = TIMER_GET_CURRENT();
	clockTicks_t last_progress = start;

	while( result == TransferInProgress )
	{
		CheckAbortKey();
		if( g_ctrlBreakDetected )
		{
			SetStatus('W', "Cancelling...");
			result = TransferAborted;
			break;
		}

		PACKET_PROCESS_MULT(5);
		Arp::driveArp();
		Tcp::drivePackets();

		if( IsControlClosed() )
		{
			result = TransferSocketError;
			break;
		}

		if( _dataSocket->isRemoteClosed() )
		{
			TouchScenarioActivity();
			result = TransferSocketError;
			break;
		}

		uint16_t est_remote_window = _dataSocket->remoteWindow;

		while( _dataSocket->outgoing.hasRoom() && est_remote_window > 0 )
		{
			CheckAbortKey();
			if( g_ctrlBreakDetected )
			{
				SetStatus('W', "Cancelling...");
				result = TransferAborted;
				break;
			}

			if( buf == NULL )
			{
				buf = (DataBuf *)TcpBuffer::getXmitBuf();
				if( buf == NULL )
					break;

				uint16_t max_bytes_to_send = _dataSocket->maxEnqueueSize;
				if( max_bytes_to_send > est_remote_window )
					max_bytes_to_send = est_remote_window;

				uint16_t bytes_to_send = fread(buf->data, 1, max_bytes_to_send, source_file);
				if( bytes_to_send == 0 )
				{
					TcpBuffer::returnXmitBuf((TcpBuffer *)buf);
					buf = NULL;
					if( feof(source_file) )
					{
						result = TransferCompleted;
						break;
					}
					if( ferror(source_file) )
						result = TransferFileError;
					break;
				}
				buf->b.dataLen = bytes_to_send;
			}

			if( buf->b.dataLen > est_remote_window )
				break;

			if( _dataSocket->enqueue(&buf->b) )
			{
				result = TransferSocketError;
				break;
			}

			est_remote_window -= buf->b.dataLen;
			last_progress = TIMER_GET_CURRENT();
			TouchScenarioActivity();
			total_sent += buf->b.dataLen;
			PACKET_PROCESS_MULT(5);
			Tcp::drivePackets();

			if( !g_ctrlBreakDetected && ShouldUpdateProgress(last_tick, last_bytes, total_sent) )
				SetTransferProgress(false, source_filename, total_sent, _activeTransfer.totalBytes);

			buf = NULL;
		}

		if( buf == NULL && result == TransferInProgress )
		{
			buf = (DataBuf *)TcpBuffer::getXmitBuf();
			if( buf != NULL )
			{
				uint16_t bytes_to_send = fread(buf->data, 1, _dataSocket->maxEnqueueSize, source_file);
				if( bytes_to_send == 0 )
				{
					TcpBuffer::returnXmitBuf((TcpBuffer *)buf);
					buf = NULL;
					if( feof(source_file) )
						result = TransferCompleted;
					else if( ferror(source_file) )
						result = TransferFileError;
				}
				else
					buf->b.dataLen = bytes_to_send;
			}
		}

		if( result == TransferInProgress &&
			IsIdleTimedOut(last_progress, _timeouts.dataIdle, "Transfer timed out waiting for send progress") )
		{
			result = TransferTimedOut;
			break;
		}
	}

	if( buf != NULL )
	{
		TcpBuffer::returnXmitBuf((TcpBuffer *)buf);
		buf = NULL;
	}

	if( result == TransferCompleted && total_sent > 0 )
		SetTransferProgress(false, source_filename, total_sent, _activeTransfer.totalBytes);

	fclose(source_file);
	CloseAndFreeDataSocket();

	bool ok = FinalizeTransfer(TransferActionPut, result, source_filename);
	ClearTransferContext();

	return ok;
}

bool FtpTransport::TryParseUnixListLine(char *line, char *nameOut, int nameOutSize, bool &isDir, uint32_t &sizeOut, char *modifyOut, int modifyOutSize)
{
	char tmp[UI_LINE_MAX];
	char *fields[16];

	CopyTrunc(tmp, sizeof(tmp), line);
	TrimBoth(tmp);

	if( tmp[0] == '\0' )
		return false;
	if( strncmp(tmp, "total ", 6) == 0 )
		return false;
	if( !(tmp[0] == 'd' || tmp[0] == '-' || tmp[0] == 'l') )
		return false;
	if( strlen(tmp) < 10 )
		return false;

	int count = 0;
	char *p = tmp;
	while( *p && count < 16 )
	{
		while( *p == ' ' || *p == '\t' )
			p++;
		if( !*p )
			break;
		fields[count++] = p;
		while( *p && *p != ' ' && *p != '\t' )
			p++;
		if( *p )
			*p++ = '\0';
	}

	if( count < 9 )
		return false;

	isDir = (fields[0][0] == 'd');
	sizeOut = strtoul(fields[4], NULL, 10);

	modifyOut[0] = '\0';
	if( modifyOutSize > 0 )
		SprintfTrunc(modifyOut, modifyOutSize, "%s %s %s", fields[5], fields[6], fields[7]);

	char *name = line;
	for( int i = 0; i < 8; i++ )
	{
		while( *name == ' ' || *name == '\t' )
			name++;
		if( *name == '\0' )
			return false;
		while( *name && *name != ' ' && *name != '\t' )
			name++;
	}
	while( *name == ' ' || *name == '\t' )
		name++;

	if( *name == '\0' )
		return false;

	TrimRight(name);

	if( fields[0][0] == 'l' )
	{
		char *arrow = strstr(name, " -> ");
		if( arrow )
			*arrow = '\0';
	}

	for( int i = 0; name[i]; i++ )
	{
		if( name[i] == '\r' || name[i] == '\n' )
		{
			name[i] = '\0';
			break;
		}
	}

	TrimBoth(name);
	if( name[0] == '\0' )
		return false;

	CopyTrunc(nameOut, (size_t)nameOutSize, name);
	return true;
}

bool FtpTransport::TryParseDosListLine(char *line, char *nameOut, int nameOutSize, bool &isDir, uint32_t &sizeOut, char *modifyOut, int modifyOutSize)
{
	char *fields[8];

	char tmp[UI_LINE_MAX];
	CopyTrunc(tmp, sizeof(tmp), line);
	TrimBoth(tmp);

	if( tmp[0] == '\0' )
		return false;
	if( !isdigit((unsigned char)tmp[0]) )
		return false;

	int count = 0;
	char *p = tmp;
	while( *p && count < 8 )
	{
		while( *p == ' ' || *p == '\t' )
			p++;
		if( !*p )
			break;
		fields[count++] = p;
		while( *p && *p != ' ' && *p != '\t' )
			p++;
		if( *p )
			*p++ = '\0';
	}

	if( count < 4 )
		return false;
	if( strchr(fields[0], '-') == NULL && strchr(fields[0], '/') == NULL )
		return false;
	if( strchr(fields[1], ':') == NULL )
		return false;

	sizeOut = 0;
	if( stricmp(fields[2], "<DIR>") == 0 )
	{
		isDir = true;
	}
	else
	{
		char *q = fields[2];
		while( *q )
		{
			if( !isdigit((unsigned char)*q) && *q != ',' )
				return false;
			q++;
		}
		isDir = false;
		uint32_t sz = 0;
		q = fields[2];
		while( *q )
		{
			if( *q != ',' ) sz = sz * 10 + (*q - '0');
			q++;
		}
		sizeOut = sz;
	}

	modifyOut[0] = '\0';
	if( modifyOutSize > 0 )
		SprintfTrunc(modifyOut, modifyOutSize, "%s %s", fields[0], fields[1]);

	char *name = line;
	for( int i = 0; i < 3; i++ )
	{
		while( *name == ' ' || *name == '\t' )
			name++;
		if( *name == '\0' )
			return false;
		while( *name && *name != ' ' && *name != '\t' )
			name++;
	}
	while( *name == ' ' || *name == '\t' )
		name++;

	if( *name == '\0' )
		return false;

	for( int i = 0; name[i]; i++ )
	{
		if( name[i] == '\r' || name[i] == '\n' )
		{
			name[i] = '\0';
			break;
		}
	}

	TrimBoth(name);
	if( name[0] == '\0' )
		return false;

	CopyTrunc(nameOut, (size_t)nameOutSize, name);
	return true;
}

void FtpTransport::ParseListLine(char *line)
{
	char name[UI_NAME_MAX];
	char modif[20];
	uint32_t size = 0;
	bool is_dir = false;

	if( !TryParseUnixListLine(line, name, sizeof(name), is_dir, size, modif, sizeof(modif)) &&
		!TryParseDosListLine(line, name, sizeof(name), is_dir, size, modif, sizeof(modif)) )
	{
		return;
	}

	if( !IsDots(name) )
		_remoteList->Add(name, is_dir ? 'd':'f', size, modif);
}

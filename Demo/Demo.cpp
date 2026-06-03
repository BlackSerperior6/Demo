#include <iostream>
#include <string>
#include <Windows.h>

const std::string com0comPath = "C:\\Program Files (x86)\\com0com\\setupc.exe";

const std::string hub4comPath = "C:\\Program Files (x86)\\hub4com-2.1.0.0-386\\hub4com.exe";

class Communicator {
private:
    HANDLE hChildStdinWr;    // Write to child's stdin
    HANDLE hChildStdoutRd;   // Read from child's stdout
    HANDLE hProcess;
    HANDLE hThread;
    bool isRunning;
    bool isElevated;
    std::string exePath;
    std::string expectedPrompt;

public:

    void SetPrompt(const std::string& prompt) 
    {
        expectedPrompt = prompt;
    }

    std::string SendAndReadUntilPrompt(const std::string& command, int timeoutMs = 5000) 
    {
        if (!SendCommand(command)) {
            return "";
        }

        std::string fullOutput;
        auto startTime = GetTickCount64();

        while (GetTickCount64() - startTime < timeoutMs) {
            std::string chunk = ReadAvailableOutput();
            if (!chunk.empty()) {
                fullOutput += chunk;

                if (fullOutput.find(expectedPrompt) != std::string::npos)
                {
                    size_t promptPos = fullOutput.find(expectedPrompt);
                    std::string response = fullOutput.substr(0, promptPos);

                    response = RemoveEchoedCommand(response, command);
                    return response;
                }
            }

            Sleep(10);
        }

        return fullOutput;
    }
    Communicator() : hChildStdinWr(NULL), hChildStdoutRd(NULL),
        hProcess(NULL), hThread(NULL), isRunning(false),
        isElevated(false) {}

    ~Communicator() 
    {
        Close();
    }

    static bool IsRunningAsAdmin() 
    {
        BOOL isAdmin = FALSE;
        PSID adminGroup = NULL;
        SID_IDENTIFIER_AUTHORITY ntAuthority = SECURITY_NT_AUTHORITY;

        if (AllocateAndInitializeSid(&ntAuthority, 2,
            SECURITY_BUILTIN_DOMAIN_RID,
            DOMAIN_ALIAS_RID_ADMINS,
            0, 0, 0, 0, 0, 0, &adminGroup)) 
        {
            CheckTokenMembership(NULL, adminGroup, &isAdmin);
            FreeSid(adminGroup);
        }

        return isAdmin == TRUE;
    }

    static bool RestartAsAdmin(const std::string& cmdLine = "") 
    {
        char exePath[MAX_PATH];
        GetModuleFileNameA(NULL, exePath, MAX_PATH);

        std::string params = cmdLine.empty() ? "" : cmdLine;

        SHELLEXECUTEINFOA sei = { 0 };
        sei.cbSize = sizeof(SHELLEXECUTEINFOA);
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.hwnd = NULL;
        sei.lpVerb = "runas";
        sei.lpFile = exePath;
        sei.lpParameters = params.c_str();
        sei.lpDirectory = NULL;
        sei.nShow = SW_NORMAL;
        sei.hInstApp = NULL;

        if (ShellExecuteExA(&sei)) 
        {
            if (sei.hProcess) 
            {
                WaitForSingleObject(sei.hProcess, INFINITE);
                CloseHandle(sei.hProcess);
            }

            return true;
        }
        return false;
    }

    bool Start(const std::string& exePath, bool requireAdmin = true) 
    {
        this->exePath = exePath;

        if (requireAdmin && !IsRunningAsAdmin()) 
        {
            std::cout << "Process requires admin rights but current process is not elevated." << std::endl;
            std::cout << "Would you like to restart this application as administrator? (y/n): ";

            char response;
            std::cin >> response;

            if (response == 'y' || response == 'Y') {
                std::cout << "Restarting as administrator..." << std::endl;

                if (RestartAsAdmin()) 
                {
                    std::cout << "Restarted as admin!" << std::endl;
                    exit(0);
                }
                else 
                {
                    std::cerr << "Failed to elevate. Error: " << GetLastError() << std::endl;
                    return false;
                }
            }
            else 
            {
                std::cerr << "Admin rights required but not granted. Exiting." << std::endl;
                return false;
            }
        }

        std::cout << "We are here!" << std::endl;

        return StartProcessInternal(exePath);
    }

    bool SendCommand(const std::string& command) 
    {
        if (!isRunning || hChildStdinWr == NULL) 
        {
            std::cerr << "Process not running or pipe not available" << std::endl;
            return false;
        }

        std::string cmdToSend = command;
        if (!cmdToSend.empty() && cmdToSend.back() != '\n') {
            cmdToSend += '\n';
        }

        DWORD bytesWritten;
        if (!WriteFile(hChildStdinWr, cmdToSend.c_str(), cmdToSend.length(),
            &bytesWritten, NULL)) {
            DWORD error = GetLastError();
            std::cerr << "Failed to write to process stdin. Error: " << error << std::endl;

            if (error == ERROR_ACCESS_DENIED) 
            {
                std::cerr << "Access denied - process may need administrator rights!" << std::endl;
            }
            return false;
        }

        std::cout << "Sent command (" << bytesWritten << " bytes): " << command << std::endl;
        return true;
    }

    std::string ReadOutput() {
        if (!isRunning || hChildStdoutRd == NULL) 
        {
            return "";
        }

        std::string output;
        char buffer[4096];
        DWORD bytesRead;

        DWORD bytesAvailable = 0;
        if (!PeekNamedPipe(hChildStdoutRd, NULL, 0, NULL, &bytesAvailable, NULL)) 
        {
            return "";
        }

        if (bytesAvailable == 0) 
        {
            return "";
        }

        while (ReadFile(hChildStdoutRd, buffer, sizeof(buffer) - 1, &bytesRead, NULL) && bytesRead > 0) 
        {
            buffer[bytesRead] = '\0';
            output += buffer;

            if (!PeekNamedPipe(hChildStdoutRd, NULL, 0, NULL, &bytesAvailable, NULL) || bytesAvailable == 0) {
                break;
            }
        }

        return output;
    }

    std::string SendAndRead(const std::string& command, int waitMs = 100) 
    {
        if (!SendCommand(command)) 
        {
            return "";
        }

        Sleep(waitMs);

        return ReadOutput();
    }

    void Close() {
        if (hChildStdinWr) 
        {
            CloseHandle(hChildStdinWr);
            hChildStdinWr = NULL;
        }

        if (hChildStdoutRd) {
            CloseHandle(hChildStdoutRd);
            hChildStdoutRd = NULL;
        }

        if (hProcess) 
        {
            WaitForSingleObject(hProcess, 5000);
            CloseHandle(hProcess);
            hProcess = NULL;
        }

        if (hThread) {
            CloseHandle(hThread);
            hThread = NULL;
        }

        isRunning = false;
    }

    bool IsRunning() const {
        if (!isRunning) return false;

        DWORD exitCode;
        if (GetExitCodeProcess(hProcess, &exitCode)) {
            if (exitCode != STILL_ACTIVE) {
                return false;
            }
        }
        return true;
    }

    bool IsElevated() const {
        return isElevated;
    }

private:

    std::string ReadAvailableOutput() {
        if (!isRunning || hChildStdoutRd == NULL) {
            return "";
        }

        std::string output;
        char buffer[4096];
        DWORD bytesRead;

        DWORD bytesAvailable = 0;
        if (!PeekNamedPipe(hChildStdoutRd, NULL, 0, NULL, &bytesAvailable, NULL) || bytesAvailable == 0) {
            return "";
        }

        while (ReadFile(hChildStdoutRd, buffer, sizeof(buffer) - 1, &bytesRead, NULL) && bytesRead > 0) 
        {
            buffer[bytesRead] = '\0';
            output += buffer;

            if (!PeekNamedPipe(hChildStdoutRd, NULL, 0, NULL, &bytesAvailable, NULL) || bytesAvailable == 0) 
            {
                break;
            }
        }

        return output;
    }

    std::string RemoveEchoedCommand(const std::string& output, const std::string& command) 
    {
        std::string result = output;
        size_t cmdPos = result.find(command);

        if (cmdPos != std::string::npos) 
        {
            size_t lineEnd = result.find('\n', cmdPos);
            if (lineEnd != std::string::npos) {
                result = result.substr(lineEnd + 1);
            }
        }
        return result;
    }

    bool StartProcessInternal(const std::string& exePath) 
    {
        std::cout << "Runned" << std::endl;
        SECURITY_ATTRIBUTES saAttr;
        saAttr.nLength = sizeof(SECURITY_ATTRIBUTES);
        saAttr.bInheritHandle = TRUE;
        saAttr.lpSecurityDescriptor = NULL;

        HANDLE hChildStdoutWr;
        if (!CreatePipe(&hChildStdoutRd, &hChildStdoutWr, &saAttr, 0)) 
        {
            std::cerr << "Failed to create stdout pipe. Error: " << GetLastError() << std::endl;
            return false;
        }

        HANDLE hChildStdinRd;
        if (!CreatePipe(&hChildStdinRd, &hChildStdinWr, &saAttr, 0)) 
        {
            std::cerr << "Failed to create stdin pipe. Error: " << GetLastError() << std::endl;
            CloseHandle(hChildStdoutRd);
            CloseHandle(hChildStdoutWr);
            return false;
        }

        HANDLE hStdoutRdTemp;
        DuplicateHandle(GetCurrentProcess(), hChildStdoutRd,
            GetCurrentProcess(), &hStdoutRdTemp,
            0, FALSE, DUPLICATE_SAME_ACCESS);
        CloseHandle(hChildStdoutRd);
        hChildStdoutRd = hStdoutRdTemp;

        HANDLE hStdinWrTemp;
        DuplicateHandle(GetCurrentProcess(), hChildStdinWr,
            GetCurrentProcess(), &hStdinWrTemp,
            0, FALSE, DUPLICATE_SAME_ACCESS);
        CloseHandle(hChildStdinWr);
        hChildStdinWr = hStdinWrTemp;

        STARTUPINFOA si;
        ZeroMemory(&si, sizeof(si));
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = hChildStdinRd;
        si.hStdOutput = hChildStdoutWr;
        si.hStdError = hChildStdoutWr;

        PROCESS_INFORMATION pi;
        ZeroMemory(&pi, sizeof(pi));

        std::string cmdLine = exePath;
        char* cmdLinePtr = &cmdLine[0];

        if (!CreateProcessA(NULL, cmdLinePtr,
            NULL, NULL,
            TRUE,
            CREATE_NO_WINDOW,
            NULL, NULL,
            &si, &pi)) {
            DWORD error = GetLastError();
            std::cerr << "Failed to create process. Error: " << error << std::endl;

            if (error == ERROR_ELEVATION_REQUIRED) {
                std::cerr << "This process requires administrator privileges!" << std::endl;
            }

            CloseHandle(hChildStdoutRd);
            CloseHandle(hChildStdinWr);
            CloseHandle(hChildStdoutWr);
            CloseHandle(hChildStdinRd);
            return false;
        }

        hProcess = pi.hProcess;
        hThread = pi.hThread;
        isRunning = true;
        isElevated = IsRunningAsAdmin();

        CloseHandle(hChildStdoutWr);
        CloseHandle(hChildStdinRd);

        std::cout << "Process started successfully! (Admin mode: " << (isElevated ? "Yes" : "No") << ")" << std::endl;
        return true;
    }
};


int main()
{
    Communicator* communicator = new Communicator();

    communicator->Start(com0comPath);
    communicator->SetPrompt("command>");

    std::cout << communicator->SendAndReadUntilPrompt("") << std::endl;

    std::cout << "Choose an action:\n1 - Create a port pair\n2 - Create a hub\n3 - Remove a pair\n4 - List all ports\n5 - quit the app." << std::endl;

    bool shouldStop = false;
	char input;
	int counter = 9;
	std::string command;

	STARTUPINFOA si = { sizeof(si) };
	PROCESS_INFORMATION pi;

    std::string firstComName;
    std::string secondComName;
    std::string output;

    char portPairNumber;

	while (!shouldStop)
	{
		std::cin >> input;

		switch (input)
		{
			case '1':
				firstComName = "COM" + std::to_string(++counter);
				secondComName = "COM" + std::to_string(++counter);

				command = "install PortName=" + firstComName + " PortName=" + secondComName;

                std::cout << command << std::endl;

                output = communicator->SendAndReadUntilPrompt(command);

                std::cout << output << std::endl;
                break;

            case '2':
                std::cout << "Comming soon..." << std::endl; // Will be calling hub4com in order to create a hub
                break;

            case '3':
                std::cout << "Enter the pair's number" << std::endl;
                std::cin >> portPairNumber;

                command = "remove" + portPairNumber;
                output = communicator->SendAndReadUntilPrompt(command);

                if (output == "")
                {
                    std::cout << "Cannot delete a paur that doesn't exists" << std::endl;
                }
                else
                {
                    std::cout << "Succesful" << std::endl;
                }

                break;

            case '4':
                command = "list";
                output = communicator->SendAndReadUntilPrompt(command);

                std::cout << output << std::endl;
                break;

            case '5':
                shouldStop = true;
                break;

			default:
				std::cout << "Unavailable action!" << std::endl;
                break;
		}
	}

    delete communicator;
    communicator = nullptr;
}

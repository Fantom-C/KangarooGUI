/*
* Author: Manash Kumar Mandal
* Modified Library introduced in Arduino Playground which does not work
* This works perfectly
* LICENSE: MIT
*/

#include "SerialPort.hpp"

SerialPort::SerialPort(const char* portName)
{
    this->connected = false;

    this->handler = CreateFileA(static_cast<LPCSTR>(portName),
        GENERIC_READ | GENERIC_WRITE,
        0,
        NULL,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        NULL);

    if (this->handler == INVALID_HANDLE_VALUE)
    {
        if (GetLastError() == ERROR_FILE_NOT_FOUND)
        {
            std::cerr << "ERROR: Handle was not attached.Reason : " << portName << " not available\n";
        }
        else
        {
            std::cerr << "ERROR!!! Bussy\n";
        }
    }
    else
    {
        DCB dcbSerialParameters = { 0 };
        COMMTIMEOUTS SerialTimeouts;
        dcbSerialParameters.DCBlength = sizeof(dcbSerialParameters);



        if (!GetCommState(this->handler, &dcbSerialParameters))
        {
            std::cerr << "Failed to get current serial parameters\n";
        }
        else
        {
            dcbSerialParameters.BaudRate = 1000000; // CBR_115200;
            dcbSerialParameters.ByteSize = 8;
            dcbSerialParameters.StopBits = ONESTOPBIT;
            dcbSerialParameters.Parity = NOPARITY;
            dcbSerialParameters.fDtrControl = 0;
            dcbSerialParameters.fDtrControl = 0;
            dcbSerialParameters.fRtsControl = 0;

            if (!SetCommState(this->handler, &dcbSerialParameters))
            {
                std::cout << "ALERT: could not set serial port parameters\n";
            }
            else
            {
                this->connected = true;
                PurgeComm(this->handler, PURGE_RXCLEAR | PURGE_TXCLEAR);
            }
            /*
            // If you say so
            dcbSerialParameters.fOutX = TRUE;
            dcbSerialParameters.fInX = TRUE;

            // Not so common settings
            dcbSerialParameters.fBinary = FALSE;
            dcbSerialParameters.fParity = FALSE;
            dcbSerialParameters.fOutxCtsFlow = FALSE;
            dcbSerialParameters.fOutxDsrFlow = FALSE;
            dcbSerialParameters.fDsrSensitivity = FALSE;
            dcbSerialParameters.fErrorChar = FALSE;
            dcbSerialParameters.fNull = FALSE;
            dcbSerialParameters.fAbortOnError = FALSE;
            //dcbSerialParameters.ByteSizeBuffer = 4096;

            if (!SetCommState(this->handler, &dcbSerialParameters))
            {
                std::cout << "ALERT: could not set serial port parameters\n";
            }
            else
            {
                SerialTimeouts.ReadIntervalTimeout = 1;
                SerialTimeouts.ReadTotalTimeoutConstant = 1;
                SerialTimeouts.ReadTotalTimeoutMultiplier = 1;
                SerialTimeouts.WriteTotalTimeoutConstant = 1;
                SerialTimeouts.WriteTotalTimeoutMultiplier = 1;

                if (!SetCommTimeouts(this->handler, &SerialTimeouts))
                {
                    std::cout << "error setting serial port timeouts\n";
                }
                else {
                    this->connected = true;
                    PurgeComm(this->handler, PURGE_RXCLEAR | PURGE_TXCLEAR);
                    //Sleep(ARDUINO_WAIT_TIME);
                }

            }
            */
        }
    }
}

SerialPort::~SerialPort()
{
    if (this->connected)
    {
        this->connected = false;
        CloseHandle(this->handler);
    }
}

// Reading bytes from serial port to buffer;
// returns read bytes count, or if error occurs, returns 0
int SerialPort::readSerialPort(char* buffer, unsigned int buf_size)
{
    DWORD bytesRead{};
    unsigned int toRead = 0;
    unsigned int countByte = 0;


    ClearCommError(this->handler, &this->errors, &this->status);

    if (this->status.cbInQue > 0)
    {
        if (this->status.cbInQue > buf_size)
        {
            toRead = buf_size;
        }
        else
        {
            toRead = this->status.cbInQue;
        }
    }

    memset((void*)buffer, 0, buf_size);    
    
    if (ReadFile(this->handler, (void*)buffer, toRead, &bytesRead, NULL))
    {
        return bytesRead;
    }

    return 0;
    
}

std::string SerialPort::readSerialPort()
{
    DWORD bytesRead{};    
    unsigned int countByte = 0;
    std::string receivedData;
    char buff[1];

    ClearCommError(this->handler, &this->errors, &this->status);

    while (ReadFile(this->handler, buff, 1, &bytesRead, NULL) && bytesRead > 0) {       
        receivedData += buff[0];        
    }
    
    return  receivedData;
    
}

// Sending provided buffer to serial port;
// returns true if succeed, false if not
int SerialPort::writeSerialPort(const char* buffer, unsigned int buf_size)
{
    DWORD bytesSend;

    if (!WriteFile(this->handler, (void*)buffer, buf_size, &bytesSend, NULL))
    {
        ClearCommError(this->handler, &this->errors, &this->status);
        return 0;
    }

    return bytesSend;
}

// Checking if serial port is connected
bool SerialPort::isConnected()
{
    if (!ClearCommError(this->handler, &this->errors, &this->status))
    {
        this->connected = false;
    }

    return this->connected;
}

void SerialPort::closeSerial()
{
    CloseHandle(this->handler);
}
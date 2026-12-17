#include <cstring>
#include "Iop_Stdio.h"
#include <cctype>
#include <cstdio>
#include "../Ps2Const.h"
#include "Iop_Ioman.h"
#include "lexical_cast_ex.h"
#include "string_format.h"
#include "Log.h"

#define LOG_NAME "iop_stdio"

#define FUNCTION_PRINTF "printf"
#define FUNCTION_PUTS "puts"

using namespace Iop;

CStdio::CStdio(uint8* ram, CIoman& ioman)
    : m_ram(ram)
    , m_ioman(ioman)
{
}

std::string CStdio::GetId() const
{
	return "stdio";
}

std::string CStdio::GetFunctionName(unsigned int functionId) const
{
	switch(functionId)
	{
	case 4:
		return FUNCTION_PRINTF;
		break;
	case 7:
		return FUNCTION_PUTS;
		break;
	default:
		return "unknown";
		break;
	}
}

void CStdio::Invoke(CMIPS& context, unsigned int functionId)
{
	switch(functionId)
	{
	case 4:
		__printf(context);
		break;
	case 7:
		context.m_State.nGPR[CMIPS::V0].nD0 = __puts(
		    context.m_State.nGPR[CMIPS::A0].nV0);
		break;
	default:
		CLog::GetInstance().Warn(LOG_NAME, "Unknown function (%d) called. PC = (%08X).\r\n",
		                         functionId, context.m_State.nPC);
		break;
	}
}

std::string CStdio::PrintFormatted(const char* format, CArgumentIterator& args)
{
	//Parses each conversion (flags, width, precision, length) and formats it
	//with the host's printf, which follows the same rules for these
	//(ps2autotests kernel/iop/libc/sprintf). The IOP prints %p as %x.
	std::string output;
	while(*format != 0)
	{
		char character = *(format++);
		if(character != '%')
		{
			output += character;
			continue;
		}
		if(*format == '%')
		{
			output += '%';
			format++;
			continue;
		}
		std::string spec = "%";
		while((*format != 0) && strchr("-+ #0", *format))
		{
			spec += *(format++);
		}
		while(isdigit(static_cast<unsigned char>(*format)))
		{
			spec += *(format++);
		}
		if(*format == '.')
		{
			spec += *(format++);
			while(isdigit(static_cast<unsigned char>(*format)))
			{
				spec += *(format++);
			}
		}
		//Arguments are 32 bits wide: length modifiers change nothing
		while((*format != 0) && strchr("hlLqjzt", *format))
		{
			format++;
		}
		char type = *format;
		if(type == 0)
		{
			break;
		}
		format++;
		char buffer[1024];
		switch(type)
		{
		case 'd':
		case 'i':
			snprintf(buffer, sizeof(buffer), (spec + 'd').c_str(), static_cast<int32>(args.GetNext()));
			break;
		case 'u':
		case 'o':
		case 'x':
		case 'X':
			snprintf(buffer, sizeof(buffer), (spec + type).c_str(), static_cast<uint32>(args.GetNext()));
			break;
		case 'p':
			snprintf(buffer, sizeof(buffer), (spec + 'x').c_str(), static_cast<uint32>(args.GetNext()));
			break;
		case 'c':
			snprintf(buffer, sizeof(buffer), (spec + 'c').c_str(), static_cast<char>(args.GetNext()));
			break;
		case 's':
		{
			uint32 stringPtr = args.GetNext();
			const char* text = reinterpret_cast<const char*>(&m_ram[stringPtr & (PS2::IOP_RAM_SIZE - 1)]);
			snprintf(buffer, sizeof(buffer), (spec + 's').c_str(), text);
		}
		break;
		default:
			//Unknown conversion: print it as is
			snprintf(buffer, sizeof(buffer), "%s%c", spec.c_str(), type);
			break;
		}
		output += buffer;
	}
	return output;
}

void CStdio::__printf(CMIPS& context)
{
	CCallArgumentIterator args(context);
	auto format = reinterpret_cast<const char*>(m_ram + args.GetNext());
	auto output = PrintFormatted(format, args);
	m_ioman.Write(CIoman::FID_STDOUT, output.length(), output.c_str());
	//Returns the number of characters printed, as the C library does.
	context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(output.length());
}

int32 CStdio::__puts(uint32 stringPtr)
{
	auto string = reinterpret_cast<const char*>(m_ram + stringPtr);
	m_ioman.Write(CIoman::FID_STDOUT, strlen(string), string);
	return 0;
}

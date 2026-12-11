/* Network settings, read from WINSOCK.INI */
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include "settings.h"
#include "pktdrv.h"

#define SETTINGS_FILE_NAME  "WINSOCK.INI"
#define PATH_SIZE           144
#define VALUE_SIZE          32
#define MESSAGE_SIZE        256

static char Settings_Path[PATH_SIZE];
static char Error_Message[MESSAGE_SIZE];

/* Build the full path of WINSOCK.INI next to the module's own file */
static BOOL Find_Settings_File(HINSTANCE module)
{
    char *last_backslash;

    if (GetModuleFileName(module, Settings_Path, PATH_SIZE) == 0)
        return FALSE;
    last_backslash = strrchr(Settings_Path, '\\');
    if (last_backslash == NULL ||
        (last_backslash - Settings_Path) + 1 + sizeof(SETTINGS_FILE_NAME)
            > PATH_SIZE)
        return FALSE;
    strcpy(last_backslash + 1, SETTINGS_FILE_NAME);
    return TRUE;
}

/*
 * Turn text such as "10.0.2.15" into an address. Exactly four numbers from
 * 0 to 255 are accepted, with nothing else before or after.
 */
static BOOL Parse_Address(const char *text, ip4_addr_t *address)
{
    unsigned int parts[4];
    int part_number;
    int digit_count;

    for (part_number = 0; part_number < 4; part_number++) {
        parts[part_number] = 0;
        for (digit_count = 0; *text >= '0' && *text <= '9'; digit_count++) {
            if (digit_count == 3)
                return FALSE;
            parts[part_number] = parts[part_number] * 10 + (*text++ - '0');
        }
        if (digit_count == 0 || parts[part_number] > 255)
            return FALSE;
        /* A dot follows each of the first three numbers */
        if (part_number < 3 && *text++ != '.')
            return FALSE;
    }
    if (*text != '\0')
        return FALSE;

    IP4_ADDR(address, parts[0], parts[1], parts[2], parts[3]);
    return TRUE;
}

/* Read one value; on failure, set Error_Message and return FALSE */
static BOOL Read_Value(const char *section, const char *name, char *value)
{
    GetPrivateProfileString(section, name, "", value, VALUE_SIZE,
                            Settings_Path);
    if (value[0] == '\0') {
        wsprintf(Error_Message, "[%s] %s is missing from\n%s",
                 section, name, (LPSTR)Settings_Path);
        return FALSE;
    }
    return TRUE;
}

static void Describe_Bad_Value(const char *section, const char *name,
                               const char *value)
{
    wsprintf(Error_Message, "[%s] %s=%s is not valid, in\n%s",
             section, name, (LPSTR)value, (LPSTR)Settings_Path);
}

static BOOL Read_Address(const char *name, ip4_addr_t *address)
{
    char value[VALUE_SIZE];

    if (!Read_Value("Network", name, value))
        return FALSE;
    if (!Parse_Address(value, address)) {
        Describe_Bad_Value("Network", name, value);
        return FALSE;
    }
    return TRUE;
}

/* Accepts "auto", or a number in hexadecimal (0x60) or decimal (96) */
static BOOL Read_Interrupt(BYTE *interrupt_number)
{
    char value[VALUE_SIZE];
    char *end_of_number;
    unsigned long number;

    if (!Read_Value("PacketDriver", "Interrupt", value))
        return FALSE;
    if (lstrcmpi(value, "auto") == 0) {
        *interrupt_number = FIND_DRIVER_INTERRUPT;
        return TRUE;
    }
    number = strtoul(value, &end_of_number, 0);
    if (*end_of_number != '\0' || number < LOWEST_DRIVER_INTERRUPT ||
        number > HIGHEST_DRIVER_INTERRUPT) {
        Describe_Bad_Value("PacketDriver", "Interrupt", value);
        return FALSE;
    }
    *interrupt_number = (BYTE)number;
    return TRUE;
}

/* UseDHCP is "yes" or "no"; missing or empty means no */
static BOOL Read_Use_Dhcp(BOOL *use_dhcp)
{
    char value[VALUE_SIZE];

    GetPrivateProfileString("Network", "UseDHCP", "", value, VALUE_SIZE,
                            Settings_Path);
    if (lstrcmpi(value, "yes") == 0) {
        *use_dhcp = TRUE;
    } else if (value[0] == '\0' || lstrcmpi(value, "no") == 0) {
        *use_dhcp = FALSE;
    } else {
        Describe_Bad_Value("Network", "UseDHCP", value);
        return FALSE;
    }
    return TRUE;
}

/* The addresses the user has to type in when not using DHCP */
static BOOL Read_Typed_Addresses(NETWORK_SETTINGS *settings)
{
    return Read_Address("IPAddress", &settings->ip_address) &&
           Read_Address("SubnetMask", &settings->subnet_mask) &&
           Read_Address("Gateway", &settings->gateway) &&
           Read_Address("DNSServer", &settings->dns_server);
}

/* HostName is optional: missing or empty leaves host_name empty */
static BOOL Read_Host_Name(char *host_name)
{
    /* Room for one character too many, so we can tell it was too long */
    char value[HOST_NAME_SETTING_SIZE + 1];

    GetPrivateProfileString("Network", "HostName", "", value, sizeof(value),
                            Settings_Path);
    if (strlen(value) >= HOST_NAME_SETTING_SIZE) {
        wsprintf(Error_Message, "[Network] HostName is longer than %d "
                 "characters, in\n%s", HOST_NAME_SETTING_SIZE - 1,
                 (LPSTR)Settings_Path);
        return FALSE;
    }
    strcpy(host_name, value);
    return TRUE;
}

const char *Settings_Load(HINSTANCE module, NETWORK_SETTINGS *settings)
{
    if (!Find_Settings_File(module))
        return "Could not work out where WINSOCK.INI should be.";

    /* With DHCP the addresses stay all zero until a server supplies them */
    memset(settings, 0, sizeof(*settings));

    if (Read_Use_Dhcp(&settings->use_dhcp) &&
        (settings->use_dhcp || Read_Typed_Addresses(settings)) &&
        Read_Interrupt(&settings->packet_driver_interrupt) &&
        Read_Host_Name(settings->host_name))
        return NULL;

    return Error_Message;
}

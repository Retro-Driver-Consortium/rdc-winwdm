Option Explicit
Const HKLM = &H80000002
Const SVC = "SYSTEM\CurrentControlSet\Services\"
Const ARP = "SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\WdmKitNdis620"
Const WOWARP = "SOFTWARE\Wow6432Node\Microsoft\Windows\CurrentVersion\Uninstall\WdmKitNdis620"
Const NT = "SOFTWARE\Microsoft\Windows NT\CurrentVersion"
Dim args, reg, result, names, types, value, service
Set args = WScript.Arguments
Set reg = GetObject("winmgmts:{impersonationLevel=impersonate}!\\.\root\default:StdRegProv")
service = args(1)
Select Case args(0)
Case "2000", "xp64", "2003x64"
    If args(0) = "2000" Then
        Require ReadString(NT, "CurrentVersion") = "5.0", "Windows 2000 version"
        Require ReadDword("SYSTEM\CurrentControlSet\Control\Windows", "CSDVersion") = 1024, "SP4"
    Else
        Require ReadString(NT, "CurrentVersion") = "5.2", "x64 version"
        Require ReadDword("SYSTEM\CurrentControlSet\Control\Windows", "CSDVersion") = 512, "SP2"
        value = ReadString("SYSTEM\CurrentControlSet\Control\ProductOptions", "ProductType")
        If args(0) = "xp64" Then
            Require value = "WinNT", "workstation edition"
        Else
            Require value = "ServerNT" Or value = "LanmanNT", "server edition"
        End If
    End If
Case "installed"
    Require ReadDword(SVC & "WDMHOST", "NdisMaxLevel") = &H614, "NdisMaxLevel 0x614"
    Require ReadDword(ARP, "NdisLevelOwned") = 1, "NdisLevelOwned"
    Require InStr(1, ReadString(ARP, "UninstallString"), "WKN6UN.EXE", vbTextCompare) > 0, "uninstall record"
    AbsentKey WOWARP
Case "bound"
    Require InStr(1, ReadString(SVC & service & "\Parameters", "WkNdis6Image"), service & ".sys", vbTextCompare) > 0, "vendor binding"
    Require InStr(1, ReadPath(SVC & service, "ImagePath"), "WKN6.SYS", vbTextCompare) > 0, "carrier service"
Case "clean"
    AbsentKey ARP
    AbsentKey WOWARP
    result = reg.GetDWORDValue(HKLM, SVC & "WDMHOST", "NdisMaxLevel", value)
    Require result = 2, "NdisMaxLevel absent, registry result " & result
    If service <> "-" Then
        AbsentKey SVC & service
        AbsentKey SVC & "EventLog\System\" & service
        AbsentKey SVC & service & "_wkc"
    End If
Case "no-kmdf"
    AbsentKey SVC & "WkWdf01000"
Case "kmdf"
    Require ReadDword(SVC & "WkWdf01000", "Type") = 1, "KMDF kernel service"
    Require ReadDword(SVC & "WkWdf01000", "Start") = 3, "KMDF demand start"
    Require InStr(1, ReadPath(SVC & "WkWdf01000", "ImagePath"), "System32\Drivers\WDF01000.SYS", vbTextCompare) > 0, "KMDF service path"
Case Else
    WScript.Quit 2
End Select
WScript.Quit 0

Sub Require(test, description)
    If IsNull(test) Or Not test Then
        WScript.Echo "REG FAIL " & description
        WScript.Quit 1
    End If
    WScript.Echo "REG PASS " & description
End Sub

Sub AbsentKey(key)
    Dim status, subkeys
    status = reg.EnumKey(HKLM, key, subkeys)
    Require status = 2, "absent " & key & " (registry result " & status & ")"
End Sub

Function ReadString(key, name)
    Dim status, data
    status = reg.GetStringValue(HKLM, key, name, data)
    Require status = 0 And Not IsNull(data), key & "\" & name
    WScript.Echo name & "=" & data
    ReadString = data
End Function

Function ReadPath(key, name)
    Dim status, data
    status = reg.GetExpandedStringValue(HKLM, key, name, data)
    If status <> 0 Or IsNull(data) Then
        ReadPath = ReadString(key, name)
    Else
        WScript.Echo name & "=" & data
        ReadPath = data
    End If
End Function

Function ReadDword(key, name)
    Dim status, data
    status = reg.GetDWORDValue(HKLM, key, name, data)
    Require status = 0 And Not IsNull(data), key & "\" & name
    WScript.Echo name & "=0x" & Hex(data)
    ReadDword = data
End Function

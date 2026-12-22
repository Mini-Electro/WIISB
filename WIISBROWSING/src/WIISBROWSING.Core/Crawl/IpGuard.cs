using System.Net;
using System.Net.Sockets;

namespace WIISBROWSING.Core.Crawl;

/// <summary>
/// Decides whether an internet address is one the crawler may connect to. The crawler runs on the user's own PC, so it must never be
/// tricked (by a link, a redirect or a hostile DNS answer) into talking to the router, another computer on the home network, a
/// cloud-metadata address or the PC itself. Only globally routable unicast addresses pass.
/// </summary>
public static class IpGuard
{
    public static bool IsPublic(IPAddress ip)
    {
        if (ip.IsIPv4MappedToIPv6) ip = ip.MapToIPv4();
        if (IPAddress.IsLoopback(ip)) return false;
        var b = ip.GetAddressBytes();
        return ip.AddressFamily switch
        {
            AddressFamily.InterNetwork => IsPublicV4(b),
            AddressFamily.InterNetworkV6 => IsPublicV6(ip, b),
            _ => false,
        };
    }

    private static bool IsPublicV4(byte[] b)
    {
        int a = b[0], c = b[1], d = b[2];
        if (a == 0 || a == 10 || a == 127) return false;                 // "this network", private, loopback
        if (a >= 224) return false;                                      // multicast, reserved, broadcast
        if (a == 100 && c >= 64 && c <= 127) return false;               // 100.64.0.0/10 shared address space (carrier-grade NAT)
        if (a == 169 && c == 254) return false;                          // link-local, including cloud metadata services
        if (a == 172 && c >= 16 && c <= 31) return false;                // private
        if (a == 192 && c == 168) return false;                          // private
        if (a == 192 && c == 0 && (d == 0 || d == 2)) return false;      // IETF protocol assignments, TEST-NET-1
        if (a == 198 && (c == 18 || c == 19)) return false;              // benchmarking
        if (a == 198 && c == 51 && d == 100) return false;               // TEST-NET-2
        if (a == 203 && c == 0 && d == 113) return false;                // TEST-NET-3
        return true;
    }

    private static bool IsPublicV6(IPAddress ip, byte[] b)
    {
        if (ip.IsIPv6LinkLocal || ip.IsIPv6SiteLocal || ip.IsIPv6Multicast) return false;
        if ((b[0] & 0xE0) != 0x20) return false;                         // only global unicast 2000::/3 can be a public host
        if (b[0] == 0x20 && b[1] == 0x01 && b[2] == 0x0d && b[3] == 0xb8) return false;   // 2001:db8::/32 documentation
        if (b[0] == 0x20 && b[1] == 0x01 && b[2] == 0x00 && b[3] == 0x00) return false;   // Teredo tunnelling
        if (b[0] == 0x20 && b[1] == 0x02) return false;                  // 6to4 tunnelling (embeds an IPv4 address)
        return true;
    }
}

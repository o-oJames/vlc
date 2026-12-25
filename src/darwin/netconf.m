/*****************************************************************************
 * netconf.m : Network configuration
 *****************************************************************************
 * Copyright (C) 2013-2018 VLC authors and VideoLAN
 *
 * Authors: Felix Paul Kühne <fkuehne # videolan org>
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation; either version 2.1 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program; if not, write to the Free Software Foundation,
 * Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include <vlc_common.h>
#include <vlc_configuration.h>
#include <vlc_network.h>
#include <vlc_url.h>

#import <Foundation/Foundation.h>

#import <TargetConditionals.h>
#if TARGET_OS_IPHONE
#if !TARGET_OS_WATCH
#include <CFNetwork/CFProxySupport.h>
#endif
#else
#include <CoreServices/CoreServices.h>
#endif

/* Global proxy (Advanced -> Network -> Proxy). An HTTP proxy is returned as
 * a URL for the HTTP stack. SOCKS proxies are handled at the transport layer
 * by the HTTP stack, so no HTTP proxy URL is returned for them. */
static bool vlc_global_socks_proxy(void)
{
    char *type = config_GetPsz("proxy-type");
    if (type == NULL)
        return false;
    bool socks = !strcmp(type, "socks4") || !strcmp(type, "socks5");
    free(type);
    return socks;
}

static char *vlc_global_http_proxy(void)
{
    char *type = config_GetPsz("proxy-type");
    if (type == NULL || strcmp(type, "http"))
    {
        free(type);
        return NULL;
    }
    free(type);

    char *host = config_GetPsz("proxy-host");
    if (host == NULL || *host == '\0')
    {
        free(host);
        return NULL;
    }

    int64_t port = config_GetInt("proxy-port");
    if (port <= 0)
        port = 80;
    if (port > 65535)
        port = 65535;

    char *user = config_GetPsz("proxy-username");
    char *pass = config_GetPsz("proxy-password");

    vlc_url_t url;
    memset(&url, 0, sizeof(url));
    url.psz_protocol = "http";
    url.psz_host = host;
    url.i_port = (unsigned)port;
    url.psz_username = (user != NULL && *user != '\0') ? user : NULL;
    url.psz_password = (pass != NULL && *pass != '\0') ? pass : NULL;

    char *ret = vlc_uri_compose(&url);
    free(host);
    free(user);
    free(pass);
    return ret;
}

char *vlc_getProxyUrl(const char *url)
{
    if (url == NULL) {
        return NULL;
    }

    if (vlc_global_socks_proxy())
        return NULL;

    char *global_proxy = vlc_global_http_proxy();
    if (global_proxy != NULL)
        return global_proxy;

#if !TARGET_OS_IPHONE
    NSDictionary *proxySettings = CFBridgingRelease(CFNetworkCopySystemProxySettings());
    if (NULL != proxySettings) {
        NSURL *requestedURL = [[NSURL alloc] initWithString:[NSString stringWithUTF8String:url]];
        NSString *scheme = requestedURL.scheme;
        NSString *proxyHost;
        NSNumber *proxyPort;

        if ([scheme caseInsensitiveCompare:@"http"] == NSOrderedSame) {
            proxyHost = proxySettings[(NSString *)kCFNetworkProxiesHTTPProxy];
            proxyPort = proxySettings[(NSString *)kCFNetworkProxiesHTTPPort];
        } else if ([scheme caseInsensitiveCompare:@"https"] == NSOrderedSame) {
            proxyHost = proxySettings[(NSString *)kCFNetworkProxiesHTTPSProxy];
            proxyPort = proxySettings[(NSString *)kCFNetworkProxiesHTTPSPort];
        } else if ([scheme caseInsensitiveCompare:@"rtsp"] == NSOrderedSame) {
            proxyHost = proxySettings[(NSString *)kCFNetworkProxiesRTSPProxy];
            proxyPort = proxySettings[(NSString *)kCFNetworkProxiesRTSPPort];
        } else if ([scheme caseInsensitiveCompare:@"ftp"] == NSOrderedSame) {
            proxyHost = proxySettings[(NSString *)kCFNetworkProxiesFTPProxy];
            proxyPort = proxySettings[(NSString *)kCFNetworkProxiesFTPPort];
        } else {
            return NULL;
        }
        if (proxyHost == NULL)
            return NULL;

        NSString *returnValue = [[NSString alloc] initWithFormat:@"%@://%@:%i", scheme, proxyHost, proxyPort.intValue];
        return strdup([returnValue UTF8String]);
    }
#endif

    return NULL;
}

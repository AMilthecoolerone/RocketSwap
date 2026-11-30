'use strict';

const rocketLeague = Process.findModuleByName('RocketLeague.exe');
if (rocketLeague === null) {
    throw new Error('RocketLeague.exe module was not found');
}

console.log('[RocketSwap diagnostics] RocketLeague.exe base=' + rocketLeague.base);

function findUniquePattern(name, pattern) {
    const matches = Memory.scanSync(rocketLeague.base, rocketLeague.size, pattern);
    if (matches.length !== 1) {
        throw new Error(name + ' signature expected exactly once, found ' + matches.length);
    }
    console.log('[RocketSwap diagnostics] ' + name + '=' + matches[0].address);
    return matches[0].address;
}

const curlEasyInit = findUniquePattern(
    'curl_easy_init',
    '48 83 EC ?? 83 3D ?? ?? ?? ?? ?? 0F 85 8D'
);
const curlEasySetopt = findUniquePattern(
    'curl_easy_setopt',
    '89 54 24 ?? 4C 89 44 24 ?? 4C 89 4C 24 ?? 48 83 EC ?? 48 85'
);
const x509VerifyCert = findUniquePattern(
    'X509_verify_cert',
    '40 53 57 B8 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 2B E0 48 8B D9'
);

const setopt = new NativeFunction(curlEasySetopt, 'int', ['pointer', 'int', 'uint64']);
const retainedUrls = [];

Interceptor.attach(curlEasyInit, {
    onLeave(handle) {
        setopt(handle, 64, 0); // CURLOPT_SSL_VERIFYPEER
        setopt(handle, 81, 0); // CURLOPT_SSL_VERIFYHOST
    }
});

Interceptor.attach(curlEasySetopt, {
    onEnter(args) {
        const CURLOPT_URL = 10002;
        if (args[1].toInt32() !== CURLOPT_URL || args[2].isNull()) {
            return;
        }
        const original = args[2].readUtf8String();
        const origin = 'https://api.rlpp.psynet.gg';
        if (original === null || !original.startsWith(origin)) {
            return;
        }
        const replacement = 'https://127.0.0.1' + original.slice(origin.length);
        const pointer = Memory.allocUtf8String(replacement);
        retainedUrls.push(pointer);
        args[2] = pointer;
        console.log('[RocketSwap diagnostics] redirect ' + original + ' -> ' + replacement);
    }
});

Interceptor.replace(
    x509VerifyCert,
    new NativeCallback(function () {
        return 1;
    }, 'int', ['pointer'])
);

console.log('[RocketSwap diagnostics] passive PsyNet redirect hooks active');

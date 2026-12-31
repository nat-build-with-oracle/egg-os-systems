// The browser's half: it asks for everything, takes what the Pi has to know out of its own offer, and writes the answer out of what the Pi says. So the Pi
// never sees a description of a session, and nobody else either: only names, passwords for this one connection, and the fingerprints of two keys.
//
//   const pi = await meet(async offer => (await fetch('/rtc', { method: 'POST', body: JSON.stringify(offer) })).json(), { picture: true, sound: true })
//   pi.channel, pi.stream, pi.connection
'use strict';

const line = (text, what) => (text.match(new RegExp(`^a=${what}:(.+?)\\r?$`, 'm')) || [])[1];

// What the Pi has to know
function essence(sdp) {
  const parts = sdp.split(/^(?=m=)/m).slice(1), key = sdp.match(/^a=fingerprint:sha-256 ([0-9a-f:]+)/im);
  if (!key) throw new Error('this browser shows no SHA-256 fingerprint');
  let picture = -1, fmtp = '';
  for (const profile of ['42e0', '4200'])                      // H.264, in packets as we cut them. The answer says the same words
    for (const part of parts.filter(p => p.startsWith('m=video')))
      for (const [, n] of part.matchAll(/^a=rtpmap:(\d+) H264\/90000/gm)) {
        const words = (part.match(new RegExp(`^a=fmtp:${n} (.+?)\\r?$`, 'm')) || [])[1] || '';
        if (picture < 0 && /packetization-mode=1/.test(words) && words.toLowerCase().includes(`profile-level-id=${profile}`)) picture = +n, fmtp = words;
      }
  // G.711 µ-law has the number 0 everywhere and G.722 the 9: twice as wide, in as many bits. Its clock runs at 8000 for a mistake of long ago (RFC 3551)
  const sound = !parts.some(p => p.startsWith('m=audio')) ? -1 : parts.some(p => p.startsWith('m=audio') && /^a=rtpmap:9 G722\/8000/m.test(p)) ? 9 : 0;
  return { parts, fmtp, offer: { name: line(sdp, 'ice-ufrag'), password: line(sdp, 'ice-pwd'), fingerprint: key[1].replaceAll(':', '').toLowerCase(), picture, sound } };
}

// The answer, as the Pi would have written it. said: { name, password, fingerprint, address, port, picture, sound }; address may be a list
function answer({ parts, fmtp, offer }, said) {
  const out = ['v=0', 'o=- 1 1 IN IP4 0.0.0.0', 's=-', 't=0 0', 'a=ice-lite', 'a=group:BUNDLE ' + parts.map(p => line(p, 'mid')).join(' '), 'a=msid-semantic: WMS *'];
  for (const part of parts) {
    const kind = part.match(/^m=(\w+)/)[1], wanted = kind === 'application' || (kind === 'video' ? offer.picture : offer.sound) >= 0;
    const way = /^a=recvonly/m.test(part) ? 'a=sendonly' : 'a=sendrecv';
    out.push(`m=${kind} ${wanted ? 9 : 0} ` + { application: 'UDP/DTLS/SCTP webrtc-datachannel', video: `UDP/TLS/RTP/SAVPF ${Math.max(offer.picture, 0)}`, audio: `UDP/TLS/RTP/SAVPF ${Math.max(offer.sound, 0)}` }[kind],
      'c=IN IP4 0.0.0.0', `a=mid:${line(part, 'mid')}`, `a=ice-ufrag:${said.name}`, `a=ice-pwd:${said.password}`, `a=fingerprint:sha-256 ${said.fingerprint}`, 'a=setup:passive',
      ...[said.address].flat().map((a, i) => `a=candidate:${i + 1} 1 udp ${2130706431 - i} ${a} ${said.port} typ host`), 'a=end-of-candidates');
    if (kind === 'application') out.push('a=sctp-port:5000', 'a=max-message-size:16384');
    if (kind === 'video' && wanted) out.push(way, 'a=rtcp-mux', `a=rtpmap:${offer.picture} H264/90000`, `a=fmtp:${offer.picture} ${fmtp}`, `a=rtcp-fb:${offer.picture} nack`,
      `a=rtcp-fb:${offer.picture} nack pli`, 'a=msid:pi picture', `a=ssrc:${said.picture} cname:pi`);
    if (kind === 'audio' && wanted) out.push(way, 'a=rtcp-mux', `a=rtpmap:${offer.sound} ${offer.sound === 9 ? 'G722' : 'PCMU'}/8000`, 'a=ptime:20', 'a=msid:pi sound', `a=ssrc:${said.sound} cname:pi`);
  }
  return out.join('\r\n') + '\r\n';
}

// ask: takes the offer to the Pi and brings back what it says. microphone: a track of ours that the Pi shall hear
async function meet(ask, { picture = false, sound = false, microphone = null } = {}) {
  const connection = new RTCPeerConnection({ iceServers: [], bundlePolicy: 'max-bundle' }), stream = new MediaStream();
  const channel = connection.createDataChannel('pi');
  channel.binaryType = 'arraybuffer';
  connection.addEventListener('track', e => {
    stream.addTrack(e.track);
    if ('jitterBufferTarget' in e.receiver) e.receiver.jitterBufferTarget = 0;       // as soon as it is there: this is a look at a screen, not a film
  });
  if (picture) connection.addTransceiver('video', { direction: 'recvonly' });
  if (microphone) connection.addTransceiver(microphone, { direction: 'sendrecv' });
  else if (sound) connection.addTransceiver('audio', { direction: 'recvonly' });
  try {
    await connection.setLocalDescription();
    const mine = essence(connection.localDescription.sdp);
    let said = await ask(mine.offer);
    // A Pi that knows G.722 says so with the end of the number of its sound (rtc.h, RTC_WIDE). An older one would send G.711 under the wrong name, a loud hiss: so once more, without
    if (mine.offer.sound === 9 && said && said.name && (said.sound & 0xffff) !== 0x0722) mine.offer.sound = 0, said = await ask(mine.offer);
    if (!said || !said.name) throw new Error((said && said.error) || 'the Pi says no');
    await connection.setRemoteDescription({ type: 'answer', sdp: answer(mine, said) });
  } catch (e) {
    connection.close();
    throw e;
  }
  return { connection, channel, stream };
}

if (typeof module !== 'undefined') module.exports = { essence, answer, meet };

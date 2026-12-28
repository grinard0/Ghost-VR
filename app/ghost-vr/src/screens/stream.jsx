// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Settings > Stream to headset: the console's PIN, who may pair, the paired headsets, the last stream and
// the games set to stream (data/remote.js; the game itself is in PS5XR's remote backend).
import {useEffect, useState} from 'react';
import {View, Text, FocusScope, ScrollView} from '@ps5-react/core';
import {COLOR, Shade, px} from '../ui/kit.jsx';
import {view as screen} from '../ui/look.js';
import {useNav} from '../ui/nav.jsx';
import {prefs} from '../data/state.js';
import {HintBar} from '../../ui.jsx';
import {Heading, LEFT, Row, askPcAddress, streamFromPcNow} from './settings.jsx';
import {showToast} from '../app/events.js';
import {CLIENT_NAME, PAIR_MINUTES, ago, changePin, closePairing, describeStatus, ensurePin, forgetHeadset, openPairing,
  pairedHeadsets, pairingNow, remoteSettings, setStreams, streamStatus, streamingGames} from '../data/remote.js';

const TONE = {good: COLOR.good, warn: COLOR.warn, bad: COLOR.bad};

// A text node holds at most 255 bytes (screens/beta.jsx): one step per line.
const STEPS = [
  `1. Install ${CLIENT_NAME} on the Quest. It comes with each Ghost VR release.`,
  '2. Press Stream to headset on a PC game’s page, then start the game.',
  `3. Open ${CLIENT_NAME}, pick Ghost VR and type the PIN once.`,
  'Best with the PS5 on a cable and the Quest on 5 GHz Wi-Fi.',
];

const read = () => {
  try {
    const settings = remoteSettings();
    const headsets = pairedHeadsets();
    return {settings, headsets, rule: pairingNow(settings, headsets), status: describeStatus(streamStatus()), games: streamingGames()};
  } catch (error) {
    return {settings: {pin: '', pairUntil: 0}, headsets: [], rule: 'first', status: null, games: [], error: error.message};
  }
};

function Para({children, color = COLOR.soft}) {
  return <Text className="font-inter text-[15px] leading-[22px]" style={{color}}>{children}</Text>;
}

/** Words to read beside the lines. */
function Card({title, children}) {
  return (
    <View className="gap-[10px] px-[22px] py-[18px] rounded-2xl" style={{backgroundColor: COLOR.glass}}>
      <Text className="font-heavy text-[17px] text-snow">{title}</Text>
      {children}
    </View>
  );
}

export function StreamScreen({hide, covered}) {
  const nav = useNav();
  const [view, setView] = useState(read);
  const [forget, setForget] = useState(null);
  const [newPin, setNewPin] = useState(false);
  const again = () => setView(read());
  // The PIN shows from the first visit; read again whenever the page comes back (a game may have streamed).
  useEffect(() => {
    if (hide || covered) return;
    try { ensurePin(); } catch { /* shown as no PIN */ }
    again();
  }, [hide, covered]);

  const {settings, headsets, rule, status, games} = view;
  const now = Math.floor(Date.now() / 1000);
  const room = screen.w - 2 * LEFT - 28, wide = Math.round(room * 0.56), narrow = room - wide;
  const minutes = Math.max(1, Math.ceil((settings.pairUntil - now) / 60));
  return (
    <FocusScope autoFocus trap restoreFocus focusKey="settings-stream" inert={covered} onBack={() => { nav.pop(); return true; }}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        <Shade />
        <ScrollView className="absolute inset-0" style={{left: px(LEFT)}} revealInsets={{top: 90, bottom: 74}}>
          <View className="pb-[100px] flex-row gap-[28px]" style={{paddingTop: px(66)}}>
          <View className="gap-[10px]" style={{width: px(wide)}}>
            <Text className="font-heavy text-[26px] text-snow mb-[8px]">Streaming</Text>
            <Heading>To a Quest</Heading>

            <View focusKey="stream-pin" autoFocus onPress={() => {}}
              className="flex-row items-center gap-[28px] px-[24px] py-[16px] rounded-2xl bg-raised/65 border-2 border-transparent focused:border-pane/70"
              style={{width: px(wide)}}>
              <View className="gap-[2px]">
                <Text className="font-mid text-[14px] text-muted">PIN</Text>
                <Text className="font-heavy text-[48px] leading-[56px] tracking-[8px] text-snow">{settings.pin || '------'}</Text>
              </View>
              <Text className="flex-1 font-inter text-[14px] leading-[20px] text-soft">
                {'Asked once per headset'}
              </Text>
            </View>
            <Row width={wide} icon="refresh" label={newPin ? 'Press again for a new PIN' : 'New PIN'} focusKey="stream-newpin"
              detail="Paired headsets keep working"
              onPress={() => {
                if (!newPin) { setNewPin(true); return; }
                setNewPin(false);
                try { changePin(); } catch (error) { showToast(error.message, {error: true}); }
                again();
              }} />

            <Heading>Pairing</Heading>
            {rule === 'first' ? (
              <Row width={wide} icon="lock" label="Open for the first headset" focusKey="stream-pairing" onPress={() => {}} selected={false}
                detail="The first to type the PIN pairs" />
            ) : rule === 'window' ? (
              <Row width={wide} icon="lock" label={`Pairing open for ${minutes} more minutes`} focusKey="stream-pairing"
                detail="Press to close it"
                onPress={() => { try { closePairing(); } catch (error) { showToast(error.message, {error: true}); } again(); }} />
            ) : (
              <Row width={wide} icon="plus" label="Pair another headset" focusKey="stream-pairing"
                detail={`Open for ${PAIR_MINUTES} minutes`}
                onPress={() => {
                  try { openPairing(); showToast('Start a game that streams, then type the PIN on the new headset'); } catch (error) { showToast(error.message, {error: true}); }
                  again();
                }} />
            )}

            {headsets.length ? <Heading>Paired headsets</Heading> : null}
            {headsets.map(headset => (
              <Row key={headset.key} width={wide} icon="vr2" label={headset.name} focusKey={`stream-headset-${headset.key.slice(-12)}`}
                detail={forget === headset.key ? 'Press again to remove it'
                  : `Last connected ${headset.last ? ago(headset.last) : 'never'}`}
                onPress={() => {
                  if (forget !== headset.key) { setForget(headset.key); return; }
                  setForget(null);
                  try { forgetHeadset(headset.key); showToast(`${headset.name} removed`); } catch (error) { showToast(error.message, {error: true}); }
                  again();
                }} />
            ))}

            {games.length ? <Heading>Games set to stream</Heading> : null}
            {games.map(game => (
              <Row key={game.title} width={wide} icon="cast" label={game.name} on focusKey={`stream-game-${game.title}`}
                detail="Press to play it on PS VR2 again"
                onPress={() => {
                  try { setStreams(game.title, false); showToast(`${game.name} plays on PS VR2 again from its next start`); } catch (error) { showToast(error.message, {error: true}); }
                  again();
                }} />
            ))}
          </View>
          <View className="gap-[10px]" style={{width: px(narrow), paddingTop: px(50)}}>
            <Heading>From a PC to PS VR2</Heading>
            <Row width={narrow} icon="server" label="Stream from PC" detail="Start the WiVRn server on the PC first" focusKey="stream-pc" onPress={() => streamFromPcNow(nav)} />
            <Row width={narrow} icon="globe" label="Your PC’s address" detail={prefs.sfpcAddress || 'Finds it on its own'} focusKey="stream-address"
              onPress={async () => { await askPcAddress(nav, prefs.sfpcAddress || ''); again(); }} />
            <View className="h-[4px]" />
            <Card title="How a Quest connects">{STEPS.map(step => <Para key={step}>{step}</Para>)}</Card>
            <Card title="Last stream">
              {status ? status.lines.map((line, i) => (
                <Para key={line} color={i === 0 && status.tone ? TONE[status.tone] : COLOR.soft}>{line}</Para>
              )) : <Para color={COLOR.muted}>None yet</Para>}
            </Card>
          </View>
          </View>
        </ScrollView>
        <HintBar items={[['circle', 'Back']]} />
      </View>
    </FocusScope>
  );
}

import { useRef, useState } from 'react';
import { StyleSheet, View } from 'react-native';

import { Button } from '@/components/button';
import { ThemedText } from '@/components/themed-text';
import { ThemedView } from '@/components/themed-view';
import { Spacing } from '@/constants/theme';
import { ApiError } from '@/services/api';
import { getHouseDoors, sendDoorCommand, type DoorAction, type HouseDoor } from '@/services/door-controls';

export function DoorControls({ houseId, demo }: { houseId: string; demo: boolean }) {
  const [expanded, setExpanded] = useState(false);
  const [loading, setLoading] = useState(false);
  const [doors, setDoors] = useState<HouseDoor[] | null>(null);
  const [message, setMessage] = useState('');
  const [pending, setPending] = useState<{ doorId: string; action: DoorAction } | null>(null);
  const sending = useRef(false);

  async function toggleControls() {
    if (expanded) {
      setExpanded(false);
      return;
    }

    setExpanded(true);
    setDoors(null);
    setMessage('');
    setLoading(true);
    try {
      setDoors(await getHouseDoors(houseId));
    } catch {
      setMessage('Could not load this house’s doors. Close and reopen the controls to try again.');
    } finally {
      setLoading(false);
    }
  }

  async function runCommand(door: HouseDoor, action: DoorAction) {
    //added this so a second tap can’t queue a command while the first request is still running.
    if (sending.current) return;
    sending.current = true;
    setPending({ doorId: door.id, action });
    setMessage('');
    try {
      await sendDoorCommand(houseId, door.id, action);
      setMessage(`${action === 'lock' ? 'Lock' : 'Unlock'} command queued for ${door.name}.`);
    } catch (error) {
      if (error instanceof ApiError && error.status === 403) {
        setMessage('Admin access is required to control this door.');
      } else if (error instanceof ApiError && (error.status === 409 ||
          error.detail === 'Door not found on an active house.')) {
        setMessage('This door is no longer available. Close and reopen the controls to refresh.');
      } else if (error instanceof ApiError && error.detail === 'Unknown endpoint.') {
        setMessage('The server did not find the door command route. Check that ostium-api is up to date.');
      } else if (error instanceof ApiError && error.status === 404) {
        setMessage('The door command service returned a 404. Check the ostium-api deployment and door setup.');
      } else {
        setMessage('Could not confirm whether the door command was queued.');
      }
    } finally {
      sending.current = false;
      setPending(null);
    }
  }

  return (
    <View style={styles.group}>
      <Button
        title={expanded ? 'Hide manual door controls' : 'Manual door controls'}
        variant="secondary"
        onPress={() => void toggleControls()}
        loading={loading}
        disabled={demo || pending !== null}
      />
      {demo && (
        <ThemedText type="small" themeColor="textSecondary">
          Manual door controls require a live connection.
        </ThemedText>
      )}
      {expanded && doors?.map(door => (
        <ThemedView key={door.id} type="backgroundElement" style={styles.door}>
          <ThemedText type="smallBold">{door.name}</ThemedText>
          {(['lock', 'unlock'] as const).map(action => (
            <Button
              key={action}
              title={`${action === 'lock' ? 'Lock' : 'Unlock'} ${door.name}`}
              variant="secondary"
              disabled={pending !== null}
              loading={pending?.doorId === door.id && pending.action === action}
              onPress={() => void runCommand(door, action)}
            />
          ))}
        </ThemedView>
      ))}
      {expanded && doors?.length === 0 && (
        <ThemedText type="small" themeColor="textSecondary">
          No doors are available for remote control at this house.
        </ThemedText>
      )}
      {expanded && message !== '' && (
        <ThemedText type="small" accessibilityRole="alert">{message}</ThemedText>
      )}
    </View>
  );
}

const styles = StyleSheet.create({
  group: {
    gap: Spacing.two,
  },
  door: {
    borderRadius: Spacing.two,
    padding: Spacing.three,
    gap: Spacing.two,
  },
});

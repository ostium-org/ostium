import { useRef, useState } from 'react';
import { View } from 'react-native';

import { Button } from '@/components/button';
import { ThemedText } from '@/components/themed-text';
import { Spacing } from '@/constants/theme';
import { updateUserRole, type AdminProfile } from '@/services/admin-management';
import type { UserRole } from '@/services/api';

const roles: UserRole[] = ['tenant', 'manager', 'admin'];

type Props = {
  profile: AdminProfile;
  currentUserId: string;
  onSaved: (role: UserRole) => void;
};

export function AdminRoleEditor({ profile, currentUserId, onSaved }: Props) {
  const [selected, setSelected] = useState<UserRole | null>(null);
  const [saving, setSaving] = useState(false);
  const [error, setError] = useState(false);
  const pending = useRef(false);

  if (profile.id === currentUserId) {
    return <ThemedText type="small">Your account</ThemedText>;
  }

  async function save(role: UserRole) {
    if (pending.current || role === profile.role) return;
    pending.current = true;
    setSaving(true);
    setError(false);

    try {
      await updateUserRole(profile.id, role);
      onSaved(role);
      setSelected(null);
    } catch {
      setError(true);
    } finally {
      pending.current = false;
      setSaving(false);
    }
  }

  return (
    <View style={{ gap: Spacing.one }}>
      {selected === null ? (
        roles.filter((role) => role !== profile.role).map((role) => (
          <Button
            key={role}
            title={`Change to ${role}`}
            variant="secondary"
            onPress={() => setSelected(role)}
          />
        ))
      ) : (
        <>
          <ThemedText>
            Change {profile.full_name?.trim() || profile.id} from {profile.role} to {selected}?
          </ThemedText>
          <Button title="Confirm change" loading={saving} onPress={() => void save(selected)} />
          <Button
            title="Cancel"
            variant="secondary"
            disabled={saving}
            onPress={() => {
              setSelected(null);
              setError(false);
            }}
          />
        </>
      )}
      {error && <ThemedText role="alert">Could not update the role. Please try again.</ThemedText>}
    </View>
  );
}
